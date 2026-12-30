#include "visible_camera.h"

#include <libcamera/base/shared_fd.h>
#include <libcamera/base/unique_fd.h>
#include <libcamera/camera.h>
#include <libcamera/camera_manager.h>
#include <libcamera/control_ids.h>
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
#include <cstdio>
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
// Request a small 320x240 Viewfinder stream but force the IMX219 2x2-binned
// full-FOV sensor mode through sensorConfig. Without the sensorConfig hint
// libcamera selects the narrower 640x480 sensor mode; requesting the full
// 1640x1232 stream works too but takes ~0.7s longer to start and burns much
// more CPU/memory. The small stream starts in ~0.1s and keeps the full FOV.
constexpr int kStreamWidth = 320;
constexpr int kStreamHeight = 240;
constexpr int kOutputWidth = 320;
constexpr int kOutputHeight = 240;
constexpr unsigned int kBufferCount = 1;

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
    bool first_frame_logged = false;
    std::chrono::steady_clock::time_point worker_start;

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
        config->sensorConfig = libcamera::SensorConfiguration();
        config->sensorConfig->outputSize = {1640, 1232};
        config->sensorConfig->bitDepth = 10;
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
        const auto status = buffer->metadata().status;
        // libcamera marks the first few frames after start() as FrameStartup.
        // The native CameraApp preview displays them immediately; rejecting
        // them here delays the first visible image by ~0.4-0.6s while the
        // pipeline waits for the first FrameSuccess frame.
        if (status != libcamera::FrameMetadata::FrameSuccess &&
            status != libcamera::FrameMetadata::FrameStartup) {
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
        const size_t count =
            static_cast<size_t>(kOutputWidth) * kOutputHeight;
        if (copy_buffer.size() != count) copy_buffer.resize(count);
        if (width == kOutputWidth && height == kOutputHeight) {
            if (!manual_rotate) {
                for (int y = 0; y < height; ++y) {
                    std::memcpy(copy_buffer.data() +
                                    static_cast<size_t>(y) * width,
                                base + static_cast<size_t>(y) * stride,
                                static_cast<size_t>(width) *
                                    sizeof(uint16_t));
                }
            } else {
                for (int y = 0; y < height; ++y) {
                    const uint16_t* src = reinterpret_cast<const uint16_t*>(
                        base + static_cast<size_t>(y) * stride);
                    const int dst_y = height - 1 - y;
                    for (int x = 0; x < width; ++x) {
                        copy_buffer[static_cast<size_t>(dst_y) * width +
                                    (width - 1 - x)] = src[x];
                    }
                }
            }
            {
                std::lock_guard<std::mutex> lock(frame_mutex);
                latest.swap(copy_buffer);
                latest_width = kOutputWidth;
                latest_height = kOutputHeight;
                ++sequence;
            }
            if (!first_frame_logged) {
                first_frame_logged = true;
                const double elapsed = std::chrono::duration<double>(
                                           std::chrono::steady_clock::now() -
                                           worker_start)
                                           .count();
                std::fprintf(stderr,
                             "thermonano: visible camera first frame %.2fs\n",
                             elapsed);
            }
            return;
        }
        auto unpack = [](uint16_t p, int& r, int& g, int& b) {
            r = ((p >> 11) & 0x1F) * 255 / 31;
            g = ((p >> 5) & 0x3F) * 255 / 63;
            b = (p & 0x1F) * 255 / 31;
        };
        auto pack = [](int r, int g, int b) -> uint16_t {
            return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) |
                                         (b >> 3));
        };
        for (int oy = 0; oy < kOutputHeight; ++oy) {
            const int ty = manual_rotate ? (kOutputHeight - 1 - oy) : oy;
            float fy = (static_cast<float>(ty) + 0.5f) * height /
                           kOutputHeight -
                       0.5f;
            fy = std::clamp(fy, 0.0f, static_cast<float>(height - 1));
            const int y0 = static_cast<int>(fy);
            const int y1 = std::min(height - 1, y0 + 1);
            const float wy = fy - static_cast<float>(y0);
            const uint16_t* row0 = reinterpret_cast<const uint16_t*>(
                base + static_cast<size_t>(y0) * stride);
            const uint16_t* row1 = reinterpret_cast<const uint16_t*>(
                base + static_cast<size_t>(y1) * stride);
            for (int ox = 0; ox < kOutputWidth; ++ox) {
                const int tx =
                    manual_rotate ? (kOutputWidth - 1 - ox) : ox;
                float fx = (static_cast<float>(tx) + 0.5f) * width /
                               kOutputWidth -
                           0.5f;
                fx = std::clamp(fx, 0.0f, static_cast<float>(width - 1));
                const int x0 = static_cast<int>(fx);
                const int x1 = std::min(width - 1, x0 + 1);
                const float wx = fx - static_cast<float>(x0);
                int r00, g00, b00, r10, g10, b10;
                int r01, g01, b01, r11, g11, b11;
                unpack(row0[x0], r00, g00, b00);
                unpack(row0[x1], r10, g10, b10);
                unpack(row1[x0], r01, g01, b01);
                unpack(row1[x1], r11, g11, b11);
                const float r0 = r00 + (r10 - r00) * wx;
                const float g0 = g00 + (g10 - g00) * wx;
                const float b0 = b00 + (b10 - b00) * wx;
                const float r1 = r01 + (r11 - r01) * wx;
                const float g1 = g01 + (g11 - g01) * wx;
                const float b1 = b01 + (b11 - b01) * wx;
                const int r = static_cast<int>(r0 + (r1 - r0) * wy);
                const int g = static_cast<int>(g0 + (g1 - g0) * wy);
                const int b = static_cast<int>(b0 + (b1 - b0) * wy);
                copy_buffer[static_cast<size_t>(oy) * kOutputWidth + ox] =
                    pack(r, g, b);
            }
        }
        {
            std::lock_guard<std::mutex> lock(frame_mutex);
            latest.swap(copy_buffer);
            latest_width = kOutputWidth;
            latest_height = kOutputHeight;
            ++sequence;
        }
        if (!first_frame_logged) {
            first_frame_logged = true;
            const double elapsed = std::chrono::duration<double>(
                                       std::chrono::steady_clock::now() -
                                       worker_start)
                                       .count();
            std::fprintf(stderr,
                         "thermonano: visible camera first frame %.2fs\n",
                         elapsed);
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
        worker_start = std::chrono::steady_clock::now();
        first_frame_logged = false;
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
