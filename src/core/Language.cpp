#include "Language.hpp"

#include <algorithm>
#include <cctype>

namespace core {

namespace {

std::string normalizeCode(std::string_view value) {
    // Accept "ru", "RU", and full tags such as "ru_RU" / "zh-TW": only the
    // primary subtag is relevant here.
    const auto separator = value.find_first_of("-_");
    if (separator != std::string_view::npos) value = value.substr(0, separator);
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return result;
}

} // namespace

std::string languageFromLocale(std::string_view language, std::string_view country) {
    const std::string languageCode = normalizeCode(language);
    const std::string countryCode = normalizeCode(country);

    if (languageCode == "en") return "english";
    if (languageCode == "ru") return "russian";
    if (languageCode == "de") return "german";
    if (languageCode == "fr") return "french";
    if (languageCode == "es") return "spanish";
    if (languageCode == "it") return "italian";
    if (languageCode == "pl") return "polish";
    if (languageCode == "pt") return countryCode == "br" ? "brazilian" : "portuguese";
    if (languageCode == "ja") return "japanese";
    if (languageCode == "ko") return "koreana";
    if (languageCode == "zh") {
        if (countryCode == "tw" || countryCode == "hk" || countryCode == "mo") return "tchinese";
        return "schinese";
    }
    if (languageCode == "tr") return "turkish";
    if (languageCode == "nl") return "dutch";
    if (languageCode == "uk") return "ukrainian";
    if (languageCode == "cs") return "czech";
    if (languageCode == "sv") return "swedish";
    return {};
}

} // namespace core
