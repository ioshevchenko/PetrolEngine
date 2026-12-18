#pragma once

#include <string>
#include <string_view>

namespace core {

// Maps an ISO-639 language code and optional ISO-3166 country code (for example
// SDL_GetPreferredLocales() entries) to the engine/game language name
// ("english", "russian", ...). Returns an empty string for unknown languages.
[[nodiscard]] std::string languageFromLocale(std::string_view language,
                                             std::string_view country = {});

} // namespace core
