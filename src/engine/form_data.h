#pragma once
#include <string>

namespace web {
enum class FormEncoding : unsigned char { Url, Plain, Multipart };
inline constexpr size_t formLimit=4u<<20;
struct FileSelection {
    std::wstring name;
    std::string bytes;
};
}
