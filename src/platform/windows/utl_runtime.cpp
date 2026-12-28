#include "platform/windows/utl_runtime.h"

#include "platform/windows/windows_system.h"

#include <windows.h>

#define UTL_STATIC_DEFINE
#include <utl/utl.h>

#include <mutex>
#include <stdexcept>
#include <utility>

namespace ipt {

struct UtlRuntime::Impl {
    struct Api {
        decltype(&utlGetVersionString) getVersionString = nullptr;
        decltype(&utlInitialize) initialize = nullptr;
        decltype(&utlGetCapabilities) getCapabilities = nullptr;
        decltype(&utlConfigure) configure = nullptr;
        decltype(&utlSetDataCallback) setDataCallback = nullptr;
        decltype(&utlStart) start = nullptr;
        decltype(&utlStop) stop = nullptr;
        decltype(&utlDestroy) destroy = nullptr;
        decltype(&utlDataBundleGetCount) dataBundleGetCount = nullptr;
        decltype(&utlRecordGetName) recordGetName = nullptr;
        decltype(&utlRecordGetDevice) recordGetDevice = nullptr;
        decltype(&utlRecordGetDescriptor) recordGetDescriptor = nullptr;
        decltype(&utlRecordGetUnit) recordGetUnit = nullptr;
        decltype(&utlRecordGetValue) recordGetValue = nullptr;
        decltype(&utlRecordGetTimestamp) recordGetTimestamp = nullptr;
        decltype(&utlRecordGetDuration) recordGetDuration = nullptr;
        decltype(&utlRecordGetPid) recordGetPid = nullptr;
        decltype(&utlRecordGetProcessName) recordGetProcessName = nullptr;
    };

    explicit Impl(const std::filesystem::path& root) {
        if (!win::isRuntimeRoot(root)) {
            throw std::runtime_error("Invalid Intel Unified Telemetry runtime: " +
                                     win::wideToUtf8(root.wstring()));
        }

        try {
            const auto bin = root / L"bin";
            if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS |
                                          LOAD_LIBRARY_SEARCH_USER_DIRS)) {
                throw std::runtime_error("SetDefaultDllDirectories failed: " +
                                         win::errorMessage(GetLastError()));
            }
            binCookie = AddDllDirectory(bin.c_str());
            if (binCookie == nullptr) {
                throw std::runtime_error("AddDllDirectory failed: " +
                                         win::errorMessage(GetLastError()));
            }
            const auto tracers = bin / L"collectors" / L"tracers";
            if (std::filesystem::is_directory(tracers)) {
                tracersCookie = AddDllDirectory(tracers.c_str());
            }

            const auto libraryPath = bin / L"unified-telemetry.dll";
            library = LoadLibraryExW(libraryPath.c_str(), nullptr,
                                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                         LOAD_LIBRARY_SEARCH_DEFAULT_DIRS |
                                         LOAD_LIBRARY_SEARCH_USER_DIRS);
            if (library == nullptr) {
                throw std::runtime_error("Cannot load unified-telemetry.dll: " +
                                         win::errorMessage(GetLastError()));
            }
            loadFunctions();
        } catch (...) {
            unload();
            throw;
        }
    }

    ~Impl() {
        stop();
        unload();
    }

    template <typename Function>
    void loadFunction(Function& function, const char* name) {
        function = reinterpret_cast<Function>(GetProcAddress(library, name));
        if (function == nullptr) {
            throw std::runtime_error("Missing UTL export " + std::string(name) + ": " +
                                     win::errorMessage(GetLastError()));
        }
    }

    void loadFunctions() {
        loadFunction(api.getVersionString, "utlGetVersionString");
        loadFunction(api.initialize, "utlInitialize");
        loadFunction(api.getCapabilities, "utlGetCapabilities");
        loadFunction(api.configure, "utlConfigure");
        loadFunction(api.setDataCallback, "utlSetDataCallback");
        loadFunction(api.start, "utlStart");
        loadFunction(api.stop, "utlStop");
        loadFunction(api.destroy, "utlDestroy");
        loadFunction(api.dataBundleGetCount, "utlDataBundleGetCount");
        loadFunction(api.recordGetName, "utlRecordGetName");
        loadFunction(api.recordGetDevice, "utlRecordGetDevice");
        loadFunction(api.recordGetDescriptor, "utlRecordGetDescriptor");
        loadFunction(api.recordGetUnit, "utlRecordGetUnit");
        loadFunction(api.recordGetValue, "utlRecordGetValue");
        loadFunction(api.recordGetTimestamp, "utlRecordGetTimestamp");
        loadFunction(api.recordGetDuration, "utlRecordGetDuration");
        loadFunction(api.recordGetPid, "utlRecordGetPid");
        loadFunction(api.recordGetProcessName, "utlRecordGetProcessName");
    }

    void unload() noexcept {
        if (library != nullptr) {
            FreeLibrary(library);
            library = nullptr;
        }
        if (tracersCookie != nullptr) {
            RemoveDllDirectory(tracersCookie);
            tracersCookie = nullptr;
        }
        if (binCookie != nullptr) {
            RemoveDllDirectory(binCookie);
            binCookie = nullptr;
        }
    }

    static void check(ut_result_t result, const char* operation) {
        if (result != UT_SUCCESS) {
            throw std::runtime_error(std::string(operation) +
                                     " failed with UTL result " +
                                     std::to_string(static_cast<int>(result)));
        }
    }

    void initialize() {
        if (session != nullptr) {
            return;
        }
        check(api.initialize(&session), "utlInitialize");
    }

    void destroySession() noexcept {
        if (session != nullptr) {
            api.destroy(session);
            session = nullptr;
        }
        running = false;
    }

    std::string getCapabilities() {
        if (running) {
            throw std::runtime_error("Capabilities cannot be queried during collection");
        }
        initialize();
        try {
            const char* json = nullptr;
            check(api.getCapabilities(session, &json), "utlGetCapabilities");
            std::string result = json == nullptr ? "{}" : json;
            destroySession();
            return result;
        } catch (...) {
            destroySession();
            throw;
        }
    }

    void startCollection(const std::string& configJson, SamplesCallback callbackFunction) {
        if (running) {
            throw std::runtime_error("Telemetry collection is already running");
        }
        {
            std::lock_guard lock(callbackMutex);
            callback = std::move(callbackFunction);
        }
        try {
            initialize();
            check(api.configure(session, configJson.c_str()), "utlConfigure");
            check(api.setDataCallback(session, &Impl::onData, this), "utlSetDataCallback");
            check(api.start(session), "utlStart");
            running = true;
        } catch (...) {
            destroySession();
            std::lock_guard lock(callbackMutex);
            callback = nullptr;
            throw;
        }
    }

    void stop() noexcept {
        if (session != nullptr && running) {
            api.stop(session);
        }
        running = false;
        destroySession();
        std::lock_guard lock(callbackMutex);
        callback = nullptr;
    }

    void warn(const std::string& message) noexcept {
        try {
            std::lock_guard lock(warningsMutex);
            if (warnings.size() < 100) {
                warnings.push_back(message);
            }
        } catch (...) {
        }
    }

    static void onData(utlDataBundle* bundle, void* context) noexcept {
        auto& self = *static_cast<Impl*>(context);
        try {
            std::uint32_t count = 0;
            const auto countResult = self.api.dataBundleGetCount(bundle, &count);
            if (countResult != UT_SUCCESS) {
                self.warn("utlDataBundleGetCount failed with result " +
                          std::to_string(static_cast<int>(countResult)));
                return;
            }

            std::vector<MetricSample> samples;
            samples.reserve(count);
            for (std::uint32_t index = 0; index < count; ++index) {
                MetricSample sample;
                const char* text = nullptr;
                const auto nameResult = self.api.recordGetName(bundle, index, &text);
                if (nameResult != UT_SUCCESS || text == nullptr) {
                    self.warn("Skipping record " + std::to_string(index) +
                              " because its name is unavailable");
                    continue;
                }
                sample.name = text;

                if (self.api.recordGetValue(bundle, index, &sample.value) != UT_SUCCESS) {
                    self.warn("Skipping record " + sample.name +
                              " because its value is unavailable");
                    continue;
                }

                auto readString = [&](auto function, std::string& target) {
                    const char* value = nullptr;
                    if (function(bundle, index, &value) == UT_SUCCESS && value != nullptr) {
                        target = value;
                    }
                };
                readString(self.api.recordGetDevice, sample.device);
                readString(self.api.recordGetDescriptor, sample.descriptor);
                readString(self.api.recordGetUnit, sample.unit);
                readString(self.api.recordGetProcessName, sample.processName);

                std::uint64_t integer64 = 0;
                if (self.api.recordGetTimestamp(bundle, index, &integer64) == UT_SUCCESS) {
                    sample.timestampNs = integer64;
                }
                if (self.api.recordGetDuration(bundle, index, &integer64) == UT_SUCCESS) {
                    sample.durationNs = integer64;
                }
                std::uint32_t integer32 = 0;
                if (self.api.recordGetPid(bundle, index, &integer32) == UT_SUCCESS) {
                    sample.pid = integer32;
                }
                samples.push_back(std::move(sample));
            }

            SamplesCallback callbackCopy;
            {
                std::lock_guard lock(self.callbackMutex);
                callbackCopy = self.callback;
            }
            if (callbackCopy && !samples.empty()) {
                callbackCopy(samples);
            }
        } catch (const std::exception& error) {
            self.warn(std::string("UTL callback error: ") + error.what());
        } catch (...) {
            self.warn("UTL callback error: unknown exception");
        }
    }

    Api api;
    HMODULE library = nullptr;
    DLL_DIRECTORY_COOKIE binCookie = nullptr;
    DLL_DIRECTORY_COOKIE tracersCookie = nullptr;
    utlSession* session = nullptr;
    bool running = false;
    SamplesCallback callback;
    std::mutex callbackMutex;
    std::mutex warningsMutex;
    std::vector<std::string> warnings;
};

UtlRuntime::UtlRuntime(const std::filesystem::path& runtimeRoot)
    : impl_(std::make_unique<Impl>(runtimeRoot)) {
}

UtlRuntime::~UtlRuntime() = default;

std::string UtlRuntime::version() const {
    const char* value = nullptr;
    Impl::check(impl_->api.getVersionString(&value), "utlGetVersionString");
    return value == nullptr ? "unknown" : value;
}

std::string UtlRuntime::capabilities() {
    return impl_->getCapabilities();
}

void UtlRuntime::start(const std::string& configJson, SamplesCallback callback) {
    impl_->startCollection(configJson, std::move(callback));
}

void UtlRuntime::stop() noexcept {
    impl_->stop();
}

std::vector<std::string> UtlRuntime::drainWarnings() {
    std::lock_guard lock(impl_->warningsMutex);
    std::vector<std::string> result;
    result.swap(impl_->warnings);
    return result;
}

}
