#include "platform/windows/named_pipe_server.h"

#include "platform/windows/windows_system.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace ipt {

struct NamedPipeServer::Impl {
    struct Client {
        HANDLE pipe = INVALID_HANDLE_VALUE;
        HANDLE writeEvent = nullptr;
        std::thread worker;
        std::atomic<bool> finished{false};

        ~Client() {
            if (pipe != INVALID_HANDLE_VALUE) {
                CloseHandle(pipe);
            }
            if (writeEvent != nullptr) {
                CloseHandle(writeEvent);
            }
        }
    };

    explicit Impl(const std::string& name) {
        std::wstring wideName = win::utf8ToWide(name);
        const std::wstring prefix = L"\\\\.\\pipe\\";
        if (wideName.rfind(prefix, 0) != 0) {
            if (wideName.empty() || wideName.find(L'\\') != std::wstring::npos) {
                throw std::runtime_error("Invalid named-pipe name");
            }
            wideName = prefix + wideName;
        }
        pipeName = std::move(wideName);
    }

    ~Impl() {
        stop();
    }

    void setError(const std::string& message) {
        std::lock_guard lock(errorMutex);
        lastErrorMessage = message;
    }

    void start() {
        if (acceptThread.joinable()) {
            throw std::runtime_error("Named-pipe server is already running");
        }
        stopping = false;
        stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (stopEvent == nullptr) {
            throw std::runtime_error("CreateEventW failed: " +
                                     win::errorMessage(GetLastError()));
        }
        try {
            acceptThread = std::thread([this] { acceptLoop(); });
        } catch (...) {
            CloseHandle(stopEvent);
            stopEvent = nullptr;
            throw;
        }
    }

    void stop() noexcept {
        stopping = true;
        if (stopEvent != nullptr) {
            SetEvent(stopEvent);
        }
        stateCv.notify_all();
        if (acceptThread.joinable()) {
            acceptThread.join();
        }

        {
            std::lock_guard lock(clientsMutex);
            for (auto& client : clients) {
                if (client->pipe != INVALID_HANDLE_VALUE) {
                    CancelIoEx(client->pipe, nullptr);
                }
            }
        }
        for (auto& client : clients) {
            if (client->worker.joinable()) {
                client->worker.join();
            }
        }
        clients.clear();
        if (stopEvent != nullptr) {
            CloseHandle(stopEvent);
            stopEvent = nullptr;
        }
    }

    void reapClients() {
        std::vector<std::unique_ptr<Client>> finished;
        {
            std::lock_guard lock(clientsMutex);
            auto iterator = clients.begin();
            while (iterator != clients.end()) {
                if ((*iterator)->finished.load(std::memory_order_acquire)) {
                    finished.push_back(std::move(*iterator));
                    iterator = clients.erase(iterator);
                } else {
                    ++iterator;
                }
            }
        }
        for (auto& client : finished) {
            if (client->worker.joinable()) {
                client->worker.join();
            }
        }
    }

    void acceptLoop() {
        while (!stopping.load(std::memory_order_acquire)) {
            reapClients();
            HANDLE pipe = CreateNamedPipeW(
                pipeName.c_str(), PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED |
                                      PIPE_REJECT_REMOTE_CLIENTS,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 4, 65536, 0, 0, nullptr);
            if (pipe == INVALID_HANDLE_VALUE) {
                if (!stopping) {
                    setError("CreateNamedPipeW failed: " +
                             win::errorMessage(GetLastError()));
                    WaitForSingleObject(stopEvent, 100);
                }
                continue;
            }

            HANDLE connectEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (connectEvent == nullptr) {
                CloseHandle(pipe);
                setError("CreateEventW failed: " + win::errorMessage(GetLastError()));
                continue;
            }

            OVERLAPPED overlapped{};
            overlapped.hEvent = connectEvent;
            BOOL connected = ConnectNamedPipe(pipe, &overlapped);
            DWORD connectError = connected ? ERROR_SUCCESS : GetLastError();
            bool success = connected || connectError == ERROR_PIPE_CONNECTED;
            if (!success && connectError == ERROR_IO_PENDING) {
                const HANDLE waits[] = {connectEvent, stopEvent};
                const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wait == WAIT_OBJECT_0) {
                    DWORD transferred = 0;
                    success = GetOverlappedResult(pipe, &overlapped, &transferred, FALSE);
                } else if (wait == WAIT_OBJECT_0 + 1) {
                    CancelIo(pipe);
                    DWORD transferred = 0;
                    GetOverlappedResult(pipe, &overlapped, &transferred, TRUE);
                } else {
                    setError("WaitForMultipleObjects failed: " +
                             win::errorMessage(GetLastError()));
                    CancelIo(pipe);
                }
            } else if (!success) {
                setError("ConnectNamedPipe failed: " + win::errorMessage(connectError));
            }
            CloseHandle(connectEvent);

            if (stopping.load(std::memory_order_acquire)) {
                CloseHandle(pipe);
                break;
            }
            if (!success) {
                CloseHandle(pipe);
                WaitForSingleObject(stopEvent, 100);
                continue;
            }

            auto client = std::make_unique<Client>();
            client->pipe = pipe;
            client->writeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (client->writeEvent == nullptr) {
                CloseHandle(pipe);
                client->pipe = INVALID_HANDLE_VALUE;
                setError("CreateEventW failed: " + win::errorMessage(GetLastError()));
                continue;
            }

            Client* rawClient = client.get();
            {
                std::lock_guard lock(clientsMutex);
                clients.push_back(std::move(client));
            }
            try {
                rawClient->worker = std::thread([this, rawClient] { clientLoop(rawClient); });
            } catch (const std::exception& error) {
                rawClient->finished = true;
                setError(std::string("Cannot start pipe client thread: ") + error.what());
            }
        }
    }

    void clientLoop(Client* client) {
        std::uint64_t seenSequence = 0;
        while (!stopping.load(std::memory_order_acquire)) {
            std::string line;
            {
                std::unique_lock lock(stateMutex);
                stateCv.wait(lock, [&] {
                    return stopping.load(std::memory_order_acquire) ||
                           latestSequence != seenSequence;
                });
                if (stopping.load(std::memory_order_acquire)) {
                    break;
                }
                seenSequence = latestSequence;
                line = latestLine;
            }
            if (line.empty() || line.back() != '\n') {
                line += '\n';
            }

            ResetEvent(client->writeEvent);
            OVERLAPPED overlapped{};
            overlapped.hEvent = client->writeEvent;
            BOOL written = WriteFile(client->pipe, line.data(),
                                     static_cast<DWORD>(line.size()), nullptr, &overlapped);
            if (!written && GetLastError() == ERROR_IO_PENDING) {
                const HANDLE waits[] = {client->writeEvent, stopEvent};
                const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wait == WAIT_OBJECT_0) {
                    DWORD transferred = 0;
                    written = GetOverlappedResult(client->pipe, &overlapped,
                                                  &transferred, FALSE);
                } else {
                    CancelIoEx(client->pipe, &overlapped);
                    DWORD transferred = 0;
                    GetOverlappedResult(client->pipe, &overlapped, &transferred, TRUE);
                    break;
                }
            }
            if (!written) {
                break;
            }
        }
        if (client->pipe != INVALID_HANDLE_VALUE) {
            DisconnectNamedPipe(client->pipe);
        }
        client->finished.store(true, std::memory_order_release);
    }

    void publish(const std::string& jsonLine) {
        {
            std::lock_guard lock(stateMutex);
            latestLine = jsonLine;
            ++latestSequence;
        }
        stateCv.notify_all();
    }

    std::wstring pipeName;
    HANDLE stopEvent = nullptr;
    std::atomic<bool> stopping{false};
    std::thread acceptThread;

    std::mutex clientsMutex;
    std::vector<std::unique_ptr<Client>> clients;

    std::mutex stateMutex;
    std::condition_variable stateCv;
    std::string latestLine;
    std::uint64_t latestSequence = 0;

    mutable std::mutex errorMutex;
    std::string lastErrorMessage;
};

NamedPipeServer::NamedPipeServer(std::string pipeName)
    : impl_(std::make_unique<Impl>(pipeName)) {
}

NamedPipeServer::~NamedPipeServer() = default;

void NamedPipeServer::start() {
    impl_->start();
}

void NamedPipeServer::publish(const std::string& jsonLine) {
    impl_->publish(jsonLine);
}

std::optional<std::string> NamedPipeServer::lastError() const {
    std::lock_guard lock(impl_->errorMutex);
    if (impl_->lastErrorMessage.empty()) {
        return std::nullopt;
    }
    return impl_->lastErrorMessage;
}

}
