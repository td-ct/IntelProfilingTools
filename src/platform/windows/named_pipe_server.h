#pragma once

#include <memory>
#include <optional>
#include <string>

namespace ipt {

class NamedPipeServer {
public:
    explicit NamedPipeServer(std::string pipeName);
    ~NamedPipeServer();

    NamedPipeServer(const NamedPipeServer&) = delete;
    NamedPipeServer& operator=(const NamedPipeServer&) = delete;

    void start();
    void publish(const std::string& jsonLine);
    std::optional<std::string> lastError() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
