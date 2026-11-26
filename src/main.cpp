#include "vcslite/cli.hpp"

#include <iostream>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <stdexcept>
#endif

#ifdef _WIN32
namespace {
std::string utf8(const wchar_t* value) {
    const auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1,
                                            nullptr, 0, nullptr, nullptr);
    if (!length) throw std::runtime_error("Cannot decode command-line argument");
    std::string result(static_cast<std::size_t>(length), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1,
                             &result[0], length, nullptr, nullptr))
        throw std::runtime_error("Cannot decode command-line argument");
    result.pop_back(); // Drop the terminating NUL from the Windows API.
    return result;
}
}

int wmain(int argc, wchar_t* argv[]) {
    try {
        SetConsoleOutputCP(CP_UTF8);
        std::vector<std::string> args;
        for (int i = 1; i < argc; ++i) args.push_back(utf8(argv[i]));
        return vcslite::CLI{}.run(args, std::cout, std::cerr);
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
#else
int main(int argc, char* argv[]) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    return vcslite::CLI{}.run(args, std::cout, std::cerr);
}
#endif
