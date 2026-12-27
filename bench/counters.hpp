#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <system_error>
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace bench {

// Grouping keeps all six counts on the same events. Reject multiplexed runs.
class Counters {
    static constexpr int count = 6;
    std::array<int, count> fds_{};

#ifdef __linux__
    void control(unsigned long op) const {
        if (ioctl(fds_[0], op, PERF_IOC_FLAG_GROUP) < 0)
            throw std::system_error(errno, std::generic_category(), "perf ioctl");
    }
#endif

public:
    Counters() { fds_.fill(-1); }
    Counters(const Counters&) = delete;
    Counters& operator=(const Counters&) = delete;
    ~Counters() {
#ifdef __linux__
        for (int fd : fds_) if (fd >= 0) close(fd);
#endif
    }

    void open_group() {
#ifdef __linux__
        constexpr unsigned events[]{PERF_COUNT_HW_CPU_CYCLES, PERF_COUNT_HW_INSTRUCTIONS,
                                    PERF_COUNT_HW_BRANCH_INSTRUCTIONS, PERF_COUNT_HW_BRANCH_MISSES,
                                    PERF_COUNT_HW_CACHE_MISSES, PERF_COUNT_HW_CACHE_L1D |
                                    (PERF_COUNT_HW_CACHE_OP_READ << 8) |
                                    (PERF_COUNT_HW_CACHE_RESULT_MISS << 16)};
        for (int i = 0; i < count; ++i) {
            perf_event_attr attr{};
            attr.type = i == count - 1 ? PERF_TYPE_HW_CACHE : PERF_TYPE_HARDWARE;
            attr.size = sizeof(attr);
            attr.config = events[i];
            attr.disabled = i == 0;
            attr.exclude_kernel = attr.exclude_hv = 1;
            attr.read_format = PERF_FORMAT_GROUP | PERF_FORMAT_TOTAL_TIME_ENABLED |
                               PERF_FORMAT_TOTAL_TIME_RUNNING;
            fds_[i] = syscall(SYS_perf_event_open, &attr, 0, -1, fds_[0], PERF_FLAG_FD_CLOEXEC);
            if (fds_[i] < 0)
                throw std::system_error(errno, std::generic_category(), "perf_event_open");
        }
#else
        throw std::runtime_error("counters require Linux");
#endif
    }

    void start() const {
#ifdef __linux__
        control(PERF_EVENT_IOC_ENABLE);
#endif
    }

    void stop() const {
#ifdef __linux__
        control(PERF_EVENT_IOC_DISABLE);
#endif
    }

    std::array<std::uint64_t, count> read_group() const {
#ifdef __linux__
        struct {
            std::uint64_t size, enabled, running;
            std::array<std::uint64_t, count> values;
        } result{};
        if (read(fds_[0], &result, sizeof(result)) != sizeof(result) ||
            result.size != count || !result.running || result.running != result.enabled)
            throw std::runtime_error("missing or multiplexed counters");
        return result.values;
#else
        return {};
#endif
    }
};
} // namespace bench
