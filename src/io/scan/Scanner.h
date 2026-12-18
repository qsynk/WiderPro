#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace wp::scan {
struct Device {
    std::string id; // Exact source identity, independent of enumeration order.
    std::string label;
};
enum class Status {
    Ok,
    Cancelled,
    Unavailable,
    Manager,
    Source,
    Feeder,
    Transfer,
    Timeout,
    Rejected
};
struct Result {
    Status status = Status::Ok;
    unsigned condition = 0;
};
// Borrowed native DIB, valid for the duration of the callback. False ends the batch.
using Receive = std::function<bool(const unsigned char *, std::size_t)>;
class Scanner {
public:
    virtual ~Scanner() = default;
    virtual Result devices(std::vector<Device> &out, const std::atomic_bool &cancel) = 0;
    virtual Result scan(const std::string &id, bool feeder, int limit, const Receive &receive,
        const std::atomic_bool &cancel) = 0;
};

class Twain final : public Scanner {
public:
    Result devices(std::vector<Device> &out, const std::atomic_bool &cancel) override;
    Result scan(const std::string &id, bool feeder, int limit, const Receive &receive,
        const std::atomic_bool &cancel) override;
};
}
