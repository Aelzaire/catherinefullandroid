#include "../imports/base/asset_setup.h"
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>

extern char **environ;

namespace {
namespace fs = std::filesystem;

bool shader_file(const fs::path& path, void** data, size_t* length, bool text) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    auto bytes = input.tellg();
    if (bytes < 0 || bytes > 32 * 1024 * 1024 || (!text && (!bytes || bytes % 4))) return false;
    auto* buffer = static_cast<char*>(std::malloc(static_cast<size_t>(bytes) + 1));
    if (!buffer) return false;
    input.seekg(0);
    if (!input.read(buffer, bytes)) {
        std::free(buffer);
        return false;
    }
    buffer[bytes] = 0;
    *data = buffer;
    *length = static_cast<size_t>(bytes);
    return true;
}

bool shader_cache_read(const fs::path& dir, void** binary, size_t* length, char** resources) {
    void* text = nullptr;
    size_t text_size;
    if (!shader_file(dir / "shader.resources", &text, &text_size, true)) return false;
    if (!shader_file(dir / "shader.spv", binary, length, false)) {
        std::free(text);
        return false;
    }
    *resources = static_cast<char*>(text);
    return true;
}

bool write_shader_input(const fs::path& path, const uint8_t* data, size_t size) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data), size);
    out.close();
    return out.good();
}
}

#ifdef __ANDROID__
#include <dlfcn.h>
#include <chrono>
// Android: the translator is a native library in the APK (Source/shader_translator_android, NativeAOT), called in
// process. Results are cached under <data>/shader-cache/<hash>/, so each shader is translated once.
extern "C" int catherine_translate_shader(const char* hash, const uint8_t* code, size_t size,
                                           const uint8_t* control, void** binary, size_t* length,
                                           char** resources) {
    if (std::strlen(hash) != 16 || std::strspn(hash, "0123456789abcdef") != 16 ||
        !size || size > 16 * 1024 * 1024) return 0;
    using Translate = int (*)(const uint8_t*, intptr_t, const uint8_t*, intptr_t, uint8_t**, intptr_t*, char**, char**);
    using Free = void (*)(void*);
    static Translate translate = nullptr;
    static Free release = nullptr;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        if (void* lib = dlopen("libcatherine_shaders.so", RTLD_NOW | RTLD_LOCAL)) {
            translate = reinterpret_cast<Translate>(dlsym(lib, "catherine_shader_translate"));
            release = reinterpret_cast<Free>(dlsym(lib, "catherine_shader_free"));
        }
        std::fprintf(stderr, "Runtime shader translator: %s\n", translate && release ? "loaded" : dlerror());
    }
    try {
        auto ready = catherine_data_root() / "shader-cache" / hash;
        if (shader_cache_read(ready, binary, length, resources)) return 1;
        if (!translate || !release) return 0;
        uint8_t* spv = nullptr;
        intptr_t spv_size = 0;
        char* text = nullptr;
        char* error = nullptr;
        const auto start = std::chrono::steady_clock::now();
        const int ok = translate(code, intptr_t(size), control, 0x800, &spv, &spv_size, &text, &error);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (!ok) {
            std::fprintf(stderr, "Runtime shader translation for %s failed: %s\n", hash, error ? error : "?");
            if (error) release(error);
            return 0;
        }
        std::fprintf(stderr, "Runtime shader translation for %s: %zd bytes in %.1f ms\n", hash, (ssize_t)spv_size, ms);
        *binary = std::malloc(size_t(spv_size));
        std::memcpy(*binary, spv, size_t(spv_size));
        *length = size_t(spv_size);
        *resources = strdup(text ? text : "");
        release(spv);
        release(text);
        // Written beside and renamed, as the background bake (DumpSetup.Store) may write the same shader.
        std::error_code ec;
        auto temporary = ready.parent_path() / ("." + std::string(hash) + ".game.tmp");
        fs::create_directories(temporary, ec);
        if (!ec) {
            std::ofstream(temporary / "shader.spv", std::ios::binary).write(static_cast<const char*>(*binary), spv_size);
            std::ofstream(temporary / "shader.resources", std::ios::binary) << *resources;
            fs::rename(temporary, ready, ec);
            if (ec) fs::remove_all(temporary, ec);
        }
        return 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Runtime shader translation for %s: %s\n", hash, e.what());
        return 0;
    }
}
#else
extern "C" int catherine_translate_shader(const char* hash, const uint8_t* code, size_t size,
                                           const uint8_t* control, void** binary, size_t* length,
                                           char** resources) {
    if (std::strlen(hash) != 16 || std::strspn(hash, "0123456789abcdef") != 16 ||
        !size || size > 16 * 1024 * 1024) return 0;
    try {
        struct stat executable;
        if (stat("/proc/self/exe", &executable)) return 0;
        const auto stamp = std::to_string(executable.st_mtim.tv_sec) + "-" + std::to_string(executable.st_mtim.tv_nsec);
        auto cache = catherine_data_root() / (getenv("RECOMPLAUNCHER_DATA") ? "cache" : "assets-setup-work") / "runtime-shaders" / stamp;
        fs::create_directories(cache);
        auto ready = cache / hash;
        if (shader_cache_read(ready, binary, length, resources)) return 1;

        std::string scratch = (cache / ".translate-XXXXXX").string();
        if (!mkdtemp(scratch.data())) return 0;
        struct Cleanup {
            fs::path directory;
            ~Cleanup() { std::error_code error; fs::remove_all(directory, error); }
        } cleanup{scratch};
        auto code_path = (cleanup.directory / "code.bin").string();
        auto ctrl_path = (cleanup.directory / "control.bin").string();
        auto output = (cleanup.directory / "shader").string();
        if (!write_shader_input(code_path, code, size) || !write_shader_input(ctrl_path, control, 0x800))
            return 0;
        char program[] = "/proc/self/exe", option[] = "--translate-shader";
        char* args[] = {program, option, code_path.data(), ctrl_path.data(), output.data(), nullptr};
        pid_t child;
        if (posix_spawn(&child, program, nullptr, nullptr, args, environ)) return 0;
        int status;
        pid_t result;
        do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
        if (result < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
            !shader_cache_read(cleanup.directory, binary, length, resources)) return 0;

        std::error_code error;
        fs::remove(code_path, error);
        fs::remove(ctrl_path, error);
        fs::rename(cleanup.directory, ready, error);
        return 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Runtime shader translation for %s: %s\n", hash, e.what());
        return 0;
    }
}
#endif
