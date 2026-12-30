#include "visible_camera.h"

#include <libcamera/base/shared_fd.h>
#include <libcamera/base/unique_fd.h>
#include <libcamera/camera.h>
#include <libcamera/camera_manager.h>
#include <libcamera/formats.h>
#include <libcamera/framebuffer.h>
#include <libcamera/orientation.h>
#include <libcamera/property_ids.h>
#include <libcamera/request.h>
#include <libcamera/stream.h>

#include <linux/dma-buf.h>
#include <linux/dma-heap.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace tn {
namespace {

constexpr const char* kDmaHeapPath = "/dev/dma_heap/default_cma_region";
constexpr int kStreamWidth = 320;
constexpr int kStreamHeight = 240;
constexpr unsigned int kBufferCount = 2;

bool configureRpiPipeline() {
    const char* existing = std::getenv("LIBCAMERA_RPI_CONFIG_FILE");
    if (existing != nullptr && *existing != '\0') return true;
    const char* paths[] = {
        "/usr/local/share/libcamera/pipeline/rpi/vc4/rpi_apps.yaml",
        "/usr/share/libcamera/pipeline/rpi/vc4/rpi_apps.yaml",
    };
    for (const char* path : paths) {
        struct stat info {};
        if (::stat(path, &info) == 0 && S_ISREG(info.st_mode)) {
            return ::setenv("LIBCAMERA_RPI_CONFIG_FILE", path, 1) == 0;
        }
    }
    return false;
}

class DmaHeap {
public:
    ~DmaHeap() { close(); }

    bool open() {
        close();
        fd_ = ::open(kDmaHeapPath, O_RDWR | O_CLOEXEC);
        return fd_ >= 0;
    }

    void close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    libcamera::UniqueFD allocate(const char* name, size_t size) const {
        if (fd_ < 0 || size == 0) return {};
        struct dma_heap_allocation_data allocation {};
        allocation.len = size;
        allocation.fd_flags = O_CLOEXEC | O_RDWR;
        if (::ioctl(fd_, DMA_HEAP_IOCTL_ALLOC, &allocation) < 0) return {};
        libcamera::UniqueFD fd(static_cast<int>(allocation.fd));
        if (name != nullptr && *name != '\0') {
            (void)::ioctl(fd.get(), DMA_BUF_SET_NAME, name);
        }
        return fd;
    }

private:
    int fd_ = -1;
};

bool syncDmaBuf(int fd, uint64_t flags) {
    if (fd < 0) return false;
    struct dma_buf_sync sync { flags };
    return ::ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync) == 0;
}

struct MappedBuffer {
    void* addr = nullptr;
    size_t map_length = 0;
    size_t data_offset = 0;
    size_t data_size = 0;
    int fd = -1;
};

struct ReadSyncGuard {
    explicit ReadSyncGuard(int fd) : fd_(fd) {
        valid_ = syncDmaBuf(fd_, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
    }
    ~ReadSyncGuard() {
        if (valid_) syncDmaBuf(fd_, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
    }
    bool valid() const { return valid_; }

private:
    int fd_ = -1;
    bool valid_ = false;
};

}  // namespace

struct VisibleCamera::Impl {
    std::thread worker;
    std::atomic<bool> started {false};
    std::atomic<bool> stop_requested {false};
    std::atomic<bool> streaming {false};

    mutable std::mutex frame_mutex;
    std::vector<uint16_t> latest;
    std::vector<uint16_t> copy_buffer;
    int latest_width = 0;
    int latest_height = 0;
    uint64_t sequence = 0;

    mutable std::mutex error_mutex;
    std::string error;

    // Only accessed by the worker (and libcamera's callback thread while
    // streaming is active).
    DmaHeap heap;
    std::unique_ptr<libcamera::CameraManager> manager;
    std::shared_ptr<libcamera::Camera> camera;
    bool acquired = false;
    std::unique_ptr<libcamera::CameraConfiguration> config;
    libcamera::Stream* stream = nullptr;
    libcamera::PixelFormat format;
    int width = 0;
    int height = 0;
    int stride = 0;
    bool manual_rotate = false;
    std::vector<std::unique_ptr<libcamera::FrameBuffer>> buffers;
    std::vector<std::unique_ptr<libcamera::Request>> requests;
    std::map<const libcamera::FrameBuffer*, MappedBuffer> mapped;

    void setError(const std::string& value) {
        std::lock_guard<std::mutex> lock(error_mutex);
        error = value;
    }

    void clearError() {
        std::lock_guard<std::mutex> lock(error_mutex);
        error.clear();
    }

    void unmapBuffers() {
        for (auto& item : mapped) {
            if (item.second.addr != nullptr && item.second.addr != MAP_FAILED) {
                ::munmap(item.second.addr, item.second.map_length);
            }
        }
        mapped.clear();
    }

    void releaseStream() {
        const bool was_streaming = streaming.exchange(false);
        if (camera) {
            camera->requestCompleted.disconnect(this);
            if (was_streaming) camera->stop();
        }
        requests.clear();
        unmapBuffers();
        buffers.clear();
        stream = nullptr;
        format = libcamera::PixelFormat();
        width = height = stride = 0;
    }

    void closeCamera() {
        releaseStream();
        if (camera) {
            if (acquired) camera->release();
            camera.reset();
        }
        acquired = false;
        config.reset();
        if (manager) {
            manager->stop();
            manager.reset();
        }
        heap.close();
    }

    bool mapBuffer(const libcamera::FrameBuffer* buffer, MappedBuffer& out) {
        const auto planes = buffer->planes();
        if (planes.empty()) return false;
        const auto& plane = planes[0];
        const long page_value = ::sysconf(_SC_PAGE_SIZE);
        const size_t page =
            page_value > 0 ? static_cast<size_t>(page_value) : 4096;
        const size_t offset = static_cast<size_t>(plane.offset);
        const size_t map_offset = offset & ~(page - 1);
        const size_t data_offset = offset - map_offset;
        const size_t map_length = data_offset + plane.length;
        void* memory = ::mmap(nullptr, map_length, PROT_READ | PROT_WRITE,
                              MAP_SHARED, plane.fd.get(), map_offset);
        if (memory == MAP_FAILED) return false;
        out.addr = memory;
        out.map_length = map_length;
        out.data_offset = data_offset;
        out.data_size = plane.length;
        out.fd = plane.fd.get();
        return true;
    }

    bool openCamera() {
        clearError();
        if (!configureRpiPipeline()) {
            setError("missing rpi_apps.yaml");
            return false;
        }
        if (!heap.open()) {
            setError("dma heap unavailable");
            return false;
        }
        manager = std::make_unique<libcamera::CameraManager>();
        if (manager->start() != 0) {
            setError("camera manager failed");
            closeCamera();
            return false;
        }

        std::shared_ptr<libcamera::Camera> selected;
        for (const auto& cam : manager->cameras()) {
            std::string model = cam->id();
            if (auto value = cam->properties().get(libcamera::properties::Model)) {
                model.assign(value->begin(), value->end());
            }
            std::string lower = model;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) {
                               return static_cast<char>(std::tolower(c));
                           });
            if (!selected || lower.find("imx219") != std::string::npos) {
                selected = cam;
                if (lower.find("imx219") != std::string::npos) break;
            }
        }
        if (!selected) {
            setError("no camera found");
            closeCamera();
            return false;
        }
        camera = selected;
        if (camera->acquire() != 0) {
            setError("camera busy");
            camera.reset();
            closeCamera();
            return false;
        }
        acquired = true;

        config = camera->generateConfiguration(
            {libcamera::StreamRole::Viewfinder});
        if (!config || config->size() != 1) {
            setError("camera config failed");
            closeCamera();
            return false;
        }
        config->orientation = libcamera::Orientation::Rotate180;
        auto& stream_config = config->at(0);
        stream_config.size.width = kStreamWidth;
        stream_config.size.height = kStreamHeight;
        stream_config.pixelFormat = libcamera::formats::RGB565;
        stream_config.bufferCount = kBufferCount;
        if (config->validate() == libcamera::CameraConfiguration::Invalid) {
            setError("camera config invalid");
            closeCamera();
            return false;
        }
        manual_rotate =
            config->orientation != libcamera::Orientation::Rotate180;
        if (camera->configure(config.get()) != 0) {
            setError("camera configure failed");
            closeCamera();
            return false;
        }
        const auto& active = config->at(0);
        stream = active.stream();
        format = active.pixelFormat;
        width = static_cast<int>(active.size.width);
        height = static_cast<int>(active.size.height);
        stride = static_cast<int>(active.stride);
        if (!stream || format != libcamera::formats::RGB565 || width <= 0 ||
            height <= 0 || stride < width * 2) {
            setError("camera format unsupported");
            closeCamera();
            return false;
        }

        buffers.reserve(kBufferCount);
        requests.reserve(kBufferCount);
        for (unsigned int i = 0; i < active.bufferCount; ++i) {
            const std::string name = "tn-visible-" + std::to_string(i);
            libcamera::UniqueFD fd =
                heap.allocate(name.c_str(), active.frameSize);
            if (!fd.isValid()) {
                setError("camera buffer alloc failed");
                closeCamera();
                return false;
            }
            std::vector<libcamera::FrameBuffer::Plane> planes(1);
            planes[0].fd = libcamera::SharedFD(std::move(fd));
            planes[0].offset = 0;
            planes[0].length = active.frameSize;
            auto buffer = std::make_unique<libcamera::FrameBuffer>(planes);
            MappedBuffer map;
            if (!mapBuffer(buffer.get(), map)) {
                setError("camera buffer map failed");
                closeCamera();
                return false;
            }
            mapped[buffer.get()] = map;
            auto request = camera->createRequest();
            if (!request || request->addBuffer(stream, buffer.get()) < 0) {
                setError("camera request failed");
                closeCamera();
                return false;
            }
            buffers.push_back(std::move(buffer));
            requests.push_back(std::move(request));
        }

        camera->requestCompleted.connect(this, &Impl::requestComplete);
        if (camera->start() != 0) {
            setError("camera start failed");
            closeCamera();
            return false;
        }
        streaming.store(true);
        for (auto& request : requests) {
            if (camera->queueRequest(request.get()) < 0) {
                setError("camera queue failed");
                closeCamera();
                return false;
            }
        }
        clearError();
        return true;
    }

    void processCompleted(libcamera::Request* request) {
        if (!request) return;
        libcamera::FrameBuffer* buffer = request->findBuffer(stream);
        if (!buffer) return;
        if (buffer->metadata().status !=
            libcamera::FrameMetadata::FrameSuccess) {
            return;
        }
        auto it = mapped.find(buffer);
        if (it == mapped.end()) return;
        const MappedBuffer& map = it->second;
        size_t bytes = map.data_size;
        const auto& meta_planes = buffer->metadata().planes();
        if (!meta_planes.empty() && meta_planes[0].bytesused > 0) {
            bytes = std::min(bytes, static_cast<size_t>(meta_planes[0].bytesused));
        }
        if (bytes < static_cast<size_t>(stride) * height) return;
        const uint8_t* base =
            static_cast<const uint8_t*>(map.addr) + map.data_offset;
        const size_t count = static_cast<size_t>(width) * height;
        if (copy_buffer.size() != count) copy_buffer.resize(count);
        if (!manual_rotate) {
            for (int y = 0; y < height; ++y) {
                std::memcpy(copy_buffer.data() + static_cast<size_t>(y) * width,
                            base + static_cast<size_t>(y) * stride,
                            static_cast<size_t>(width) * sizeof(uint16_t));
            }
        } else {
            for (int y = 0; y < height; ++y) {
                const uint16_t* src = reinterpret_cast<const uint16_t*>(
                    base + static_cast<size_t>(y) * stride);
                const int dst_y = height - 1 - y;
                for (int x = 0; x < width; ++x) {
                    const int dst_x = width - 1 - x;
                    copy_buffer[static_cast<size_t>(dst_y) * width + dst_x] =
                        src[x];
                }
            }
        }
        {
            std::lock_guard<std::mutex> lock(frame_mutex);
            latest.swap(copy_buffer);
            latest_width = width;
            latest_height = height;
            ++sequence;
        }
    }

    void requestComplete(libcamera::Request* request) {
        if (!streaming.load() || request == nullptr) return;
        if (request->status() == libcamera::Request::RequestCancelled) return;
        libcamera::FrameBuffer* buffer = request->findBuffer(stream);
        if (buffer != nullptr) {
            auto it = mapped.find(buffer);
            if (it != mapped.end()) {
                ReadSyncGuard guard(it->second.fd);
                if (guard.valid()) processCompleted(request);
            }
        }
        request->reuse();
        if (buffer != nullptr && request->addBuffer(stream, buffer) < 0) {
            return;
        }
        if (streaming.load() && camera) {
            (void)camera->queueRequest(request);
        }
    }

    void workerMain() {
        while (!stop_requested.load()) {
            if (openCamera()) {
                clearError();
                while (!stop_requested.load()) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(40));
                }
                closeCamera();
            } else {
                closeCamera();
                for (int i = 0; i < 50 && !stop_requested.load(); ++i) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(40));
                }
            }
        }
    }
};

VisibleCamera::VisibleCamera() : impl_(std::make_unique<Impl>()) {}

VisibleCamera::~VisibleCamera() { stop(); }

void VisibleCamera::start() {
    bool expected = false;
    if (!impl_->started.compare_exchange_strong(expected, true)) return;
    if (impl_->worker.joinable()) impl_->worker.join();
    impl_->stop_requested.store(false);
    impl_->worker = std::thread([this]() { impl_->workerMain(); });
}

void VisibleCamera::stop() {
    if (!impl_->started.exchange(false)) return;
    impl_->stop_requested.store(true);
    if (impl_->worker.joinable()) impl_->worker.join();
    {
        std::lock_guard<std::mutex> lock(impl_->frame_mutex);
        impl_->latest.clear();
        impl_->latest_width = 0;
        impl_->latest_height = 0;
        ++impl_->sequence;
    }
    impl_->setError("");
}

uint64_t VisibleCamera::frameSequence() const {
    std::lock_guard<std::mutex> lock(impl_->frame_mutex);
    return impl_->sequence;
}

bool VisibleCamera::snapshot(std::vector<uint16_t>& rgb565, int& width,
                             int& height) const {
    std::lock_guard<std::mutex> lock(impl_->frame_mutex);
    if (impl_->latest.empty() || impl_->latest_width <= 0 ||
        impl_->latest_height <= 0) {
        return false;
    }
    rgb565 = impl_->latest;
    width = impl_->latest_width;
    height = impl_->latest_height;
    return true;
}

std::string VisibleCamera::lastError() const {
    std::lock_guard<std::mutex> lock(impl_->error_mutex);
    return impl_->error;
}

}  // namespace tn
