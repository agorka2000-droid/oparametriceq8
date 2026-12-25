#include "preset_file.h"

#include "params.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace opeq
{

namespace
{
constexpr char kStateMagic[4] = {'O', 'P', 'Q', '8'};
constexpr uint32_t kStateVersion = 1;
constexpr uint32_t kMaxStateValues = 4096;

constexpr uint32_t Tag(const char (&s)[5])
{
    return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16) | (uint32_t(uint8_t(s[2])) << 8) | uint32_t(uint8_t(s[3]));
}
constexpr uint32_t kLegacyId = Tag("OPE8");
constexpr size_t kFxpHeader = 56;  ///< up to the values
constexpr size_t kFxbHeader = 156; ///< up to the first program
constexpr size_t kNameSize = 28;

void PutLe(std::string& s, uint64_t v, int bytes)
{
    for (int i = 0; i < bytes; ++i) s.push_back(char((v >> (8 * i)) & 0xFF));
}
uint64_t GetLe(const char* p, int bytes)
{
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= uint64_t(uint8_t(p[i])) << (8 * i);
    return v;
}
void PutBe32(std::string& s, uint32_t v)
{
    for (int i = 3; i >= 0; --i) s.push_back(char((v >> (8 * i)) & 0xFF));
}
uint32_t GetBe32(const std::string& s, size_t at)
{
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) v = (v << 8) | uint8_t(s[at + i]);
    return v;
}
} // namespace

std::string WriteState(const ParamValues& values)
{
    std::string s(kStateMagic, 4);
    PutLe(s, kStateVersion, 4);
    PutLe(s, values.size(), 4);
    for (const auto& [id, value] : values)
    {
        uint64_t bits = 0;
        std::memcpy(&bits, &value, 8);
        PutLe(s, id, 4);
        PutLe(s, bits, 8);
    }
    return s;
}

bool ReadState(const std::string& s, ParamValues& values)
{
    values.clear();
    if (s.size() < 12 || std::memcmp(s.data(), kStateMagic, 4) != 0) return false;
    if (GetLe(s.data() + 4, 4) != kStateVersion) return false;
    const uint64_t n = GetLe(s.data() + 8, 4);
    if (n > kMaxStateValues || s.size() < 12 + n * 12) return false;
    values.reserve(size_t(n));
    for (size_t i = 0; i < n; ++i)
    {
        const char* p = s.data() + 12 + i * 12;
        const uint64_t bits = GetLe(p + 4, 8);
        double v = 0;
        std::memcpy(&v, &bits, 8);
        if (std::isfinite(v)) values.emplace_back(uint32_t(GetLe(p, 4)), v);
    }
    return true;
}

std::string WriteFxp(const std::vector<float>& norm, const std::string& name)
{
    std::string s;
    PutBe32(s, Tag("CcnK"));
    PutBe32(s, uint32_t(kFxpHeader - 8 + size_t(kLegacyParams) * 4)); // the size after this field
    PutBe32(s, Tag("FxCk"));
    PutBe32(s, 1);
    PutBe32(s, kLegacyId);
    PutBe32(s, 1);
    PutBe32(s, uint32_t(kLegacyParams));
    std::string n = name.substr(0, kNameSize - 1);
    n.resize(kNameSize, '\0');
    s += n;
    for (int i = 0; i < kLegacyParams; ++i)
    {
        const float v = i < int(norm.size()) ? norm[size_t(i)] : 0.0f;
        uint32_t bits = 0;
        std::memcpy(&bits, &v, 4);
        PutBe32(s, bits);
    }
    return s;
}

bool ReadPreset(const std::string& s, std::vector<float>& norm, std::string& name, std::string& error)
{
    error = "This is not a preset file (.fxp or .fxb).";
    size_t at = 0;
    if (s.size() < kFxpHeader || GetBe32(s, 0) != Tag("CcnK")) return false;
    if (GetBe32(s, 8) == Tag("FxBk"))
    {
        if (GetBe32(s, 16) != kLegacyId)
        {
            error = "This bank belongs to another plug-in.";
            return false;
        }
        const uint32_t programs = GetBe32(s, 24);
        const uint32_t current = GetBe32(s, 12) >= 2 ? GetBe32(s, 28) : 0; // the field came with version 2
        const size_t size = kFxpHeader + size_t(kLegacyParams) * 4;
        at = kFxbHeader + size * (current < programs ? current : 0);
        if (programs == 0 || s.size() < at + kFxpHeader || GetBe32(s, at) != Tag("CcnK"))
        {
            error = "This bank file is damaged.";
            return false;
        }
    }
    if (GetBe32(s, at + 8) != Tag("FxCk"))
    {
        error = "This kind of preset file is not supported.";
        return false;
    }
    if (GetBe32(s, at + 16) != kLegacyId)
    {
        error = "This preset belongs to another plug-in.";
        return false;
    }
    if (GetBe32(s, at + 24) != uint32_t(kLegacyParams) || s.size() < at + kFxpHeader + size_t(kLegacyParams) * 4)
    {
        error = "This preset file is damaged.";
        return false;
    }
    const char* n = s.data() + at + 28;
    name.assign(n, size_t(std::find(n, n + kNameSize, '\0') - n));
    norm.resize(size_t(kLegacyParams));
    for (size_t i = 0; i < norm.size(); ++i)
    {
        const uint32_t bits = GetBe32(s, at + kFxpHeader + i * 4);
        std::memcpy(&norm[i], &bits, 4);
    }
    error.clear();
    return true;
}

} // namespace opeq
