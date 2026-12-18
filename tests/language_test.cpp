#include "test_main.hpp"

#include "core/Language.hpp"

TEST_CASE(language_from_locale_maps_common_languages) {
    CHECK_EQ(core::languageFromLocale("ru", "RU"), std::string("russian"));
    CHECK_EQ(core::languageFromLocale("RU", "ru"), std::string("russian"));
    CHECK_EQ(core::languageFromLocale("en", "US"), std::string("english"));
    CHECK_EQ(core::languageFromLocale("de", "DE"), std::string("german"));
    CHECK_EQ(core::languageFromLocale("fr", "FR"), std::string("french"));
    CHECK_EQ(core::languageFromLocale("es", "ES"), std::string("spanish"));
    CHECK_EQ(core::languageFromLocale("it", "IT"), std::string("italian"));
    CHECK_EQ(core::languageFromLocale("pl", "PL"), std::string("polish"));
    CHECK_EQ(core::languageFromLocale("ja", "JP"), std::string("japanese"));
    CHECK_EQ(core::languageFromLocale("ko", "KR"), std::string("koreana"));
    CHECK_EQ(core::languageFromLocale("tr", "TR"), std::string("turkish"));
    CHECK_EQ(core::languageFromLocale("nl", "NL"), std::string("dutch"));
    CHECK_EQ(core::languageFromLocale("uk", "UA"), std::string("ukrainian"));
    CHECK_EQ(core::languageFromLocale("cs", "CZ"), std::string("czech"));
    CHECK_EQ(core::languageFromLocale("sv", "SE"), std::string("swedish"));
}

TEST_CASE(language_from_locale_handles_region_variants) {
    CHECK_EQ(core::languageFromLocale("zh", "CN"), std::string("schinese"));
    CHECK_EQ(core::languageFromLocale("zh", "TW"), std::string("tchinese"));
    CHECK_EQ(core::languageFromLocale("zh", "HK"), std::string("tchinese"));
    CHECK_EQ(core::languageFromLocale("zh", "MO"), std::string("tchinese"));
    CHECK_EQ(core::languageFromLocale("zh", ""), std::string("schinese"));
    CHECK_EQ(core::languageFromLocale("pt", "BR"), std::string("brazilian"));
    CHECK_EQ(core::languageFromLocale("pt", "PT"), std::string("portuguese"));
    CHECK_EQ(core::languageFromLocale("pt", ""), std::string("portuguese"));
    CHECK_EQ(core::languageFromLocale("ru_RU", ""), std::string("russian"));
    CHECK_EQ(core::languageFromLocale("zh-TW", ""), std::string("schinese"));
}

TEST_CASE(language_from_locale_returns_empty_for_unknown_or_missing) {
    CHECK_EQ(core::languageFromLocale("", ""), std::string());
    CHECK_EQ(core::languageFromLocale("xx", "XX"), std::string());
    CHECK_EQ(core::languageFromLocale("", "RU"), std::string());
}
