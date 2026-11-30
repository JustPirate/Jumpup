#include "jumpup/route/route_manager.hpp"

#include <cctype>
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <memory>
#include <string>
#include <string_view>
#include <unistd.h>

namespace jumpup::route {

namespace {

class ProcSysctlClient final : public ISysctlClient {
public:
    common::Result<int> read_int(std::string_view path) override {
        const std::string path_str(path);
        const int fd = ::open(path_str.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            return common::Result<int>::err(
                common::Error::from_errno(errno, path_str));
        }

        char buf[64]{};
        ssize_t n = 0;
        do {
            n = ::read(fd, buf, sizeof(buf) - 1);
        } while (n < 0 && errno == EINTR);
        const int saved_errno = errno;
        ::close(fd);

        if (n < 0) {
            return common::Result<int>::err(
                common::Error::from_errno(saved_errno, path_str));
        }

        std::string_view sv(buf, static_cast<std::size_t>(n));
        while (!sv.empty() &&
               std::isspace(static_cast<unsigned char>(sv.front()))) {
            sv.remove_prefix(1);
        }
        while (!sv.empty() &&
               std::isspace(static_cast<unsigned char>(sv.back()))) {
            sv.remove_suffix(1);
        }
        if (sv.empty()) {
            return common::Result<int>::err(EINVAL,
                                            "empty sysctl value: " + path_str);
        }

        int value = 0;
        const char* begin = sv.data();
        const char* end = sv.data() + sv.size();
        const auto [ptr, ec] = std::from_chars(begin, end, value, 10);
        if (ec != std::errc{} || ptr != end) {
            return common::Result<int>::err(
                EINVAL, "non-integer sysctl value in " + path_str);
        }
        return common::Result<int>::ok(value);
    }

    common::Result<void> write_int(std::string_view path, int value) override {
        const std::string path_str(path);
        const int fd = ::open(path_str.c_str(), O_WRONLY | O_CLOEXEC);
        if (fd < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, path_str));
        }

        const std::string payload = std::to_string(value) + "\n";
        std::size_t written = 0;
        while (written < payload.size()) {
            const ssize_t n = ::write(fd, payload.data() + written,
                                      payload.size() - written);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                const int saved_errno = errno;
                ::close(fd);
                return common::Result<void>::err(
                    common::Error::from_errno(saved_errno, path_str));
            }
            written += static_cast<std::size_t>(n);
        }
        ::close(fd);
        return common::Result<void>::ok();
    }
};

}  // namespace

std::unique_ptr<ISysctlClient> create_proc_sysctl_client() {
    return std::make_unique<ProcSysctlClient>();
}

}  // namespace jumpup::route
