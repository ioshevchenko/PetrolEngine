#include "ShaderDesc.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <unordered_set>

#include "core/ModuleContext.hpp"

namespace render::shader {
    namespace {

        struct JsonValue {
            enum class Kind { Null, Bool, Number, String, Array, Object };

            Kind kind = Kind::Null;
            bool boolean = false;
            double number = 0.0;
            std::string string;
            std::vector<JsonValue> array;
            std::vector<std::pair<std::string, JsonValue>> object;

            const JsonValue* find(std::string_view key) const {
                for (const auto& [name, value] : object) {
                    if (name == key) return &value;
                }
                return nullptr;
            }
        };

        struct ParseError : std::runtime_error {
            using std::runtime_error::runtime_error;
        };

        class JsonParser {
        public:
            explicit JsonParser(std::string_view input) : m_input(input) {}

            JsonValue parse() {
                skipWhitespace();
                JsonValue value = parseValue();
                skipWhitespace();
                if (m_pos != m_input.size()) fail("unexpected trailing characters");
                return value;
            }

        private:
            std::string_view m_input;
            size_t m_pos = 0;

            [[noreturn]] void fail(const std::string& message) const {
                throw ParseError("JSON error at byte " + std::to_string(m_pos) + ": " + message);
            }

            void skipWhitespace() {
                while (m_pos < m_input.size()) {
                    const char c = m_input[m_pos];
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++m_pos;
                    else break;
                }
            }

            char peek() const {
                return m_pos < m_input.size() ? m_input[m_pos] : '\0';
            }

            bool consume(char expected) {
                skipWhitespace();
                if (m_pos < m_input.size() && m_input[m_pos] == expected) {
                    ++m_pos;
                    return true;
                }
                return false;
            }

            void expect(char expected) {
                if (!consume(expected)) {
                    fail(std::string("expected '") + expected + "'");
                }
            }

            JsonValue parseValue() {
                skipWhitespace();
                const char c = peek();
                if (c == '{') return parseObject();
                if (c == '[') return parseArray();
                if (c == '"') {
                    JsonValue v;
                    v.kind = JsonValue::Kind::String;
                    v.string = parseString();
                    return v;
                }
                if (c == 't' && m_input.substr(m_pos, 4) == "true") {
                    m_pos += 4;
                    JsonValue v;
                    v.kind = JsonValue::Kind::Bool;
                    v.boolean = true;
                    return v;
                }
                if (c == 'f' && m_input.substr(m_pos, 5) == "false") {
                    m_pos += 5;
                    JsonValue v;
                    v.kind = JsonValue::Kind::Bool;
                    v.boolean = false;
                    return v;
                }
                if (c == 'n' && m_input.substr(m_pos, 4) == "null") {
                    m_pos += 4;
                    return {};
                }
                if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
                fail("unexpected value");
            }

            JsonValue parseObject() {
                JsonValue v;
                v.kind = JsonValue::Kind::Object;
                expect('{');
                if (consume('}')) return v;
                for (;;) {
                    skipWhitespace();
                    if (peek() != '"') fail("expected object key");
                    std::string key = parseString();
                    expect(':');
                    JsonValue value = parseValue();
                    for (const auto& [existing, unused] : v.object) {
                        (void)unused;
                        if (existing == key) fail("duplicate object key '" + key + "'");
                    }
                    v.object.emplace_back(std::move(key), std::move(value));
                    if (consume('}')) break;
                    expect(',');
                }
                return v;
            }

            JsonValue parseArray() {
                JsonValue v;
                v.kind = JsonValue::Kind::Array;
                expect('[');
                if (consume(']')) return v;
                for (;;) {
                    v.array.push_back(parseValue());
                    if (consume(']')) break;
                    expect(',');
                }
                return v;
            }

            std::string parseString() {
                expect('"');
                std::string out;
                while (m_pos < m_input.size()) {
                    const unsigned char c = static_cast<unsigned char>(m_input[m_pos++]);
                    if (c == '"') return out;
                    if (c < 0x20) fail("control character in string");
                    if (c != '\\') {
                        out.push_back(static_cast<char>(c));
                        continue;
                    }
                    if (m_pos >= m_input.size()) fail("unterminated escape");
                    const char esc = m_input[m_pos++];
                    switch (esc) {
                        case '"': out.push_back('"'); break;
                        case '\\': out.push_back('\\'); break;
                        case '/': out.push_back('/'); break;
                        case 'b': out.push_back('\b'); break;
                        case 'f': out.push_back('\f'); break;
                        case 'n': out.push_back('\n'); break;
                        case 'r': out.push_back('\r'); break;
                        case 't': out.push_back('\t'); break;
                        case 'u': {
                            if (m_pos + 4 > m_input.size()) fail("truncated unicode escape");
                            uint32_t cp = 0;
                            for (int i = 0; i < 4; ++i) {
                                const char h = m_input[m_pos++];
                                cp <<= 4;
                                if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
                                else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                                else fail("invalid unicode escape");
                            }
                            if (cp <= 0x7F) {
                                out.push_back(static_cast<char>(cp));
                            } else if (cp <= 0x7FF) {
                                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            } else {
                                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            }
                            break;
                        }
                        default: fail("invalid escape");
                    }
                }
                fail("unterminated string");
            }

            JsonValue parseNumber() {
                const size_t start = m_pos;
                if (peek() == '-') ++m_pos;
                if (m_pos >= m_input.size()) fail("invalid number");
                if (m_input[m_pos] == '0') {
                    ++m_pos;
                } else if (m_input[m_pos] >= '1' && m_input[m_pos] <= '9') {
                    while (m_pos < m_input.size() && m_input[m_pos] >= '0' && m_input[m_pos] <= '9') ++m_pos;
                } else {
                    fail("invalid number");
                }
                if (peek() == '.') {
                    ++m_pos;
                    if (m_pos >= m_input.size() || m_input[m_pos] < '0' || m_input[m_pos] > '9')
                        fail("invalid fraction");
                    while (m_pos < m_input.size() && m_input[m_pos] >= '0' && m_input[m_pos] <= '9') ++m_pos;
                }
                if (peek() == 'e' || peek() == 'E') {
                    ++m_pos;
                    if (peek() == '+' || peek() == '-') ++m_pos;
                    if (m_pos >= m_input.size() || m_input[m_pos] < '0' || m_input[m_pos] > '9')
                        fail("invalid exponent");
                    while (m_pos < m_input.size() && m_input[m_pos] >= '0' && m_input[m_pos] <= '9') ++m_pos;
                }
                JsonValue v;
                v.kind = JsonValue::Kind::Number;
                const std::string text(m_input.substr(start, m_pos - start));
                char* end = nullptr;
                v.number = std::strtod(text.c_str(), &end);
                if (!end || end != text.c_str() + text.size() || !std::isfinite(v.number))
                    fail("invalid number");
                return v;
            }
        };

        [[noreturn]] void schemaError(const std::string& context, const std::string& message) {
            throw ParseError(context + ": " + message);
        }

        void requireObject(const JsonValue& v, const std::string& context) {
            if (v.kind != JsonValue::Kind::Object) schemaError(context, "expected object");
        }

        void requireKeys(const JsonValue& obj,
                         std::initializer_list<std::string_view> allowed,
                         const std::string& context) {
            requireObject(obj, context);
            for (const auto& [key, unused] : obj.object) {
                (void)unused;
                const bool known = std::any_of(allowed.begin(), allowed.end(),
                                               [&](std::string_view a) { return a == key; });
                if (!known) schemaError(context, "unknown field '" + key + "'");
            }
        }

        const JsonValue* optionalField(const JsonValue& obj, std::string_view key) {
            return obj.find(key);
        }

        const JsonValue& requiredField(const JsonValue& obj, std::string_view key,
                                       const std::string& context) {
            if (const auto* value = obj.find(key)) return *value;
            schemaError(context, "missing field '" + std::string(key) + "'");
        }

        std::string stringValue(const JsonValue& v, const std::string& context) {
            if (v.kind != JsonValue::Kind::String) schemaError(context, "expected string");
            return v.string;
        }

        bool boolValue(const JsonValue& v, const std::string& context) {
            if (v.kind != JsonValue::Kind::Bool) schemaError(context, "expected boolean");
            return v.boolean;
        }

        float numberValue(const JsonValue& v, const std::string& context) {
            if (v.kind != JsonValue::Kind::Number) schemaError(context, "expected number");
            const float out = static_cast<float>(v.number);
            if (!std::isfinite(out)) schemaError(context, "number is out of range");
            return out;
        }

        uint32_t uintValue(const JsonValue& v, const std::string& context) {
            if (v.kind != JsonValue::Kind::Number || v.number < 0 ||
                std::floor(v.number) != v.number || v.number > 4294967295.0)
                schemaError(context, "expected non-negative integer");
            return static_cast<uint32_t>(v.number);
        }

        bool oneOf(std::string_view value, std::initializer_list<std::string_view> values) {
            return std::any_of(values.begin(), values.end(),
                               [&](std::string_view item) { return item == value; });
        }

        void validateDepthFunc(const std::string& value, const std::string& context) {
            if (!oneOf(value, {"less", "less_equal", "equal", "greater", "greater_equal", "always"}))
                schemaError(context, "invalid depth_func '" + value + "'");
        }

        void validateCullMode(const std::string& value, const std::string& context) {
            if (!oneOf(value, {"none", "front", "back"}))
                schemaError(context, "invalid cull_mode '" + value + "'");
        }

        void validateBlendFactor(const std::string& value, const std::string& context) {
            if (!oneOf(value, {"zero", "one", "src_alpha", "inv_src_alpha", "dst_alpha",
                               "inv_dst_alpha", "src_color", "inv_src_color", "dest_color",
                               "dst_color", "inv_dest_color", "inv_dst_color"}))
                schemaError(context, "invalid blend factor '" + value + "'");
        }

        RenderStatePatch parseRenderStatePatch(const JsonValue& v, const std::string& context) {
            requireKeys(v,
                        {"depth_enable", "depth_write", "depth_func", "cull_mode", "blend_enable",
                         "src_blend", "dst_blend", "color_write", "depth_bias", "slope_bias"},
                        context);
            RenderStatePatch p;
            if (const auto* x = optionalField(v, "depth_enable"))
                p.depthEnable = boolValue(*x, context + ".depth_enable");
            if (const auto* x = optionalField(v, "depth_write"))
                p.depthWrite = boolValue(*x, context + ".depth_write");
            if (const auto* x = optionalField(v, "depth_func")) {
                std::string s = stringValue(*x, context + ".depth_func");
                validateDepthFunc(s, context + ".depth_func");
                p.depthFunc = std::move(s);
            }
            if (const auto* x = optionalField(v, "cull_mode")) {
                std::string s = stringValue(*x, context + ".cull_mode");
                validateCullMode(s, context + ".cull_mode");
                p.cullMode = std::move(s);
            }
            if (const auto* x = optionalField(v, "blend_enable"))
                p.blendEnable = boolValue(*x, context + ".blend_enable");
            if (const auto* x = optionalField(v, "src_blend")) {
                std::string s = stringValue(*x, context + ".src_blend");
                validateBlendFactor(s, context + ".src_blend");
                p.srcBlend = std::move(s);
            }
            if (const auto* x = optionalField(v, "dst_blend")) {
                std::string s = stringValue(*x, context + ".dst_blend");
                validateBlendFactor(s, context + ".dst_blend");
                p.dstBlend = std::move(s);
            }
            if (const auto* x = optionalField(v, "color_write"))
                p.colorWrite = boolValue(*x, context + ".color_write");
            if (const auto* x = optionalField(v, "depth_bias"))
                p.depthBias = numberValue(*x, context + ".depth_bias");
            if (const auto* x = optionalField(v, "slope_bias"))
                p.slopeBias = numberValue(*x, context + ".slope_bias");
            return p;
        }

        std::vector<std::string> parseStringArray(const JsonValue& v, const std::string& context,
                                                  bool allowEmpty, bool unique = false) {
            if (v.kind != JsonValue::Kind::Array) schemaError(context, "expected array");
            if (!allowEmpty && v.array.empty()) schemaError(context, "must not be empty");
            std::vector<std::string> out;
            out.reserve(v.array.size());
            for (size_t i = 0; i < v.array.size(); ++i) {
                std::string s = stringValue(v.array[i], context + "[" + std::to_string(i) + "]");
                if (s.empty()) schemaError(context, "entries must not be empty");
                if (unique && std::find(out.begin(), out.end(), s) != out.end())
                    schemaError(context, "duplicate entry '" + s + "'");
                out.push_back(std::move(s));
            }
            return out;
        }

        MaterialParamType parseParamType(const std::string& value, const std::string& context) {
            if (value == "float") return MaterialParamType::Float;
            if (value == "vec2") return MaterialParamType::Vec2;
            if (value == "vec3") return MaterialParamType::Vec3;
            if (value == "vec4") return MaterialParamType::Vec4;
            schemaError(context, "invalid parameter type '" + value + "'");
        }

        std::array<float, 4> parseDefaultValue(const JsonValue& v, MaterialParamType type,
                                               const std::string& context) {
            const uint32_t components = materialParamComponents(type);
            std::array<float, 4> out{0.f, 0.f, 0.f, 0.f};
            if (v.kind == JsonValue::Kind::Number) {
                if (components != 1) schemaError(context, "expected array for vector default");
                out[0] = numberValue(v, context);
                return out;
            }
            if (v.kind != JsonValue::Kind::Array || v.array.size() != components)
                schemaError(context, "default must contain " + std::to_string(components) + " number(s)");
            for (uint32_t i = 0; i < components; ++i)
                out[i] = numberValue(v.array[i], context + "[" + std::to_string(i) + "]");
            return out;
        }

        std::string lowerAscii(std::string value) {
            for (char& c : value)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return value;
        }

        TextureFallback parseFallback(const std::string& value, const std::string& context) {
            if (value == "white") return TextureFallback::White;
            if (value == "black") return TextureFallback::Black;
            if (value == "flatNormal") return TextureFallback::FlatNormal;
            if (value == "transparent") return TextureFallback::Transparent;
            schemaError(context, "invalid texture fallback '" + value + "'");
        }

        MaterialShaderDesc parseShader(const JsonValue& obj, std::string_view rootId) {
            const std::string contextBase = "shader";
            requireKeys(obj,
                        {"name", "module", "vertexEntry", "fragmentEntry", "vertexLayout",
                         "renderStates", "defines", "variants", "textures", "materialParams"},
                        contextBase);
            MaterialShaderDesc desc;
            desc.rootId = std::string(rootId);
            desc.name = stringValue(requiredField(obj, "name", contextBase), contextBase + ".name");
            if (desc.name.empty()) schemaError(contextBase + ".name", "must not be empty");
            const std::string context = "shader '" + desc.name + "'";

            if (rootId == "core") {
                if (!desc.name.starts_with("engine/"))
                    schemaError(context, "core shaders must use the engine/* prefix");
            } else {
                if (desc.name.starts_with("engine/"))
                    schemaError(context, "modules must not override engine/* shaders");
                if (!desc.name.starts_with(std::string(rootId) + "/"))
                    schemaError(context, "module shaders must use the '" + std::string(rootId) + "/*' prefix");
            }

            desc.module = stringValue(requiredField(obj, "module", context), context + ".module");
            if (desc.module.empty()) schemaError(context + ".module", "must not be empty");
            if (const auto* x = optionalField(obj, "vertexEntry"))
                desc.vertexEntry = stringValue(*x, context + ".vertexEntry");
            if (const auto* x = optionalField(obj, "fragmentEntry"))
                desc.fragmentEntry = stringValue(*x, context + ".fragmentEntry");
            if (const auto* x = optionalField(obj, "vertexLayout"))
                desc.vertexLayout = stringValue(*x, context + ".vertexLayout");
            if (desc.vertexEntry.empty() || desc.fragmentEntry.empty() || desc.vertexLayout.empty())
                schemaError(context, "entry points and vertexLayout must not be empty");

            if (const auto* x = optionalField(obj, "defines"))
                desc.defines = parseStringArray(*x, context + ".defines", true, true);

            if (const auto* x = optionalField(obj, "renderStates")) {
                if (x->kind == JsonValue::Kind::String) {
                    desc.renderStatePreset = stringValue(*x, context + ".renderStates");
                    if (desc.renderStatePreset.empty())
                        schemaError(context + ".renderStates", "preset name must not be empty");
                } else if (x->kind == JsonValue::Kind::Object) {
                    desc.hasInlineRenderStates = true;
                    desc.inlineRenderStates = RenderStateDesc{};
                    parseRenderStatePatch(*x, context + ".renderStates").applyTo(desc.inlineRenderStates);
                } else {
                    schemaError(context + ".renderStates", "expected preset string or object");
                }
            }

            if (const auto* variants = optionalField(obj, "variants")) {
                if (variants->kind != JsonValue::Kind::Array)
                    schemaError(context + ".variants", "expected array");
                for (size_t i = 0; i < variants->array.size(); ++i) {
                    const std::string vctx = context + ".variants[" + std::to_string(i) + "]";
                    const auto& v = variants->array[i];
                    requireKeys(v, {"when", "defines", "renderStates"}, vctx);
                    ShaderVariantDesc variant;
                    variant.when = parseStringArray(requiredField(v, "when", vctx), vctx + ".when",
                                                    false, true);
                    if (const auto* x = optionalField(v, "defines"))
                        variant.defines = parseStringArray(*x, vctx + ".defines", true, true);
                    if (const auto* x = optionalField(v, "renderStates")) {
                        variant.overrideRenderStates = true;
                        if (x->kind == JsonValue::Kind::String) {
                            variant.renderStatesIsPreset = true;
                            variant.renderStatePreset = stringValue(*x, vctx + ".renderStates");
                            if (variant.renderStatePreset.empty())
                                schemaError(vctx + ".renderStates", "preset name must not be empty");
                        } else if (x->kind == JsonValue::Kind::Object) {
                            variant.renderStatePatch = parseRenderStatePatch(*x, vctx + ".renderStates");
                            if (variant.renderStatePatch.empty())
                                schemaError(vctx + ".renderStates", "object must set at least one state");
                        } else {
                            schemaError(vctx + ".renderStates", "expected preset string or object");
                        }
                    }
                    desc.variants.push_back(std::move(variant));
                }
            }

            std::unordered_set<std::string> textureSlots;
            if (const auto* textures = optionalField(obj, "textures")) {
                if (textures->kind != JsonValue::Kind::Array)
                    schemaError(context + ".textures", "expected array");
                for (size_t i = 0; i < textures->array.size(); ++i) {
                    const std::string tctx = context + ".textures[" + std::to_string(i) + "]";
                    const auto& t = textures->array[i];
                    requireKeys(t, {"slot", "resource", "sampler", "fallback"}, tctx);
                    TextureSlotDesc slot;
                    slot.slot = stringValue(requiredField(t, "slot", tctx), tctx + ".slot");
                    slot.resource = stringValue(requiredField(t, "resource", tctx), tctx + ".resource");
                    if (slot.slot.empty() || slot.resource.empty())
                        schemaError(tctx, "slot and resource must not be empty");
                    if (!textureSlots.insert(slot.slot).second)
                        schemaError(tctx, "duplicate texture slot '" + slot.slot + "'");
                    if (const auto* x = optionalField(t, "sampler")) {
                        slot.sampler = stringValue(*x, tctx + ".sampler");
                    } else {
                        slot.sampler = "aniso_wrap";
                    }
                    if (slot.sampler.empty()) schemaError(tctx + ".sampler", "must not be empty");
                    if (const auto* x = optionalField(t, "fallback")) {
                        slot.fallback = parseFallback(stringValue(*x, tctx + ".fallback"),
                                                      tctx + ".fallback");
                    } else {
                        const std::string loweredSlot = lowerAscii(slot.slot);
                        const std::string loweredResource = lowerAscii(slot.resource);
                        slot.fallback = (loweredSlot.find("normal") != std::string::npos ||
                                         loweredResource.find("normal") != std::string::npos)
                                            ? TextureFallback::FlatNormal
                                            : TextureFallback::White;
                    }
                    desc.textures.push_back(std::move(slot));
                }
            }

            if (const auto* params = optionalField(obj, "materialParams")) {
                const std::string pctx = context + ".materialParams";
                requireKeys(*params, {"cbuffer", "register", "fields"}, pctx);
                MaterialParamsDesc mp;
                mp.cbuffer = stringValue(requiredField(*params, "cbuffer", pctx), pctx + ".cbuffer");
                if (mp.cbuffer.empty()) schemaError(pctx + ".cbuffer", "must not be empty");
                if (const auto* x = optionalField(*params, "register"))
                    mp.registerName = stringValue(*x, pctx + ".register");
                if (mp.registerName.empty()) mp.registerName = "b2";
                const auto& fields = requiredField(*params, "fields", pctx);
                if (fields.kind != JsonValue::Kind::Array || fields.array.empty())
                    schemaError(pctx + ".fields", "expected non-empty array");

                std::unordered_set<std::string> names;
                struct Span { uint32_t begin, end; std::string name; };
                std::vector<Span> spans;
                for (size_t i = 0; i < fields.array.size(); ++i) {
                    const std::string fctx = pctx + ".fields[" + std::to_string(i) + "]";
                    const auto& f = fields.array[i];
                    requireKeys(f, {"name", "type", "offset", "default"}, fctx);
                    MaterialParamDesc field;
                    field.name = stringValue(requiredField(f, "name", fctx), fctx + ".name");
                    if (field.name.empty()) schemaError(fctx + ".name", "must not be empty");
                    if (!names.insert(field.name).second)
                        schemaError(fctx, "duplicate field name '" + field.name + "'");
                    const std::string typeName = stringValue(requiredField(f, "type", fctx), fctx + ".type");
                    field.type = parseParamType(typeName, fctx + ".type");
                    if (const auto* x = optionalField(f, "offset"))
                        field.offset = uintValue(*x, fctx + ".offset");
                    const uint32_t size = materialParamComponents(field.type) * 4u;
                    if (field.offset % 4u != 0)
                        schemaError(fctx + ".offset", "must be 4-byte aligned");
                    if (const auto* x = optionalField(f, "default"))
                        field.defaultValue = parseDefaultValue(*x, field.type, fctx + ".default");
                    spans.push_back({field.offset, field.offset + size, field.name});
                    mp.fields.push_back(std::move(field));
                }
                std::sort(spans.begin(), spans.end(),
                          [](const Span& a, const Span& b) { return a.begin < b.begin; });
                for (size_t i = 1; i < spans.size(); ++i) {
                    if (spans[i].begin < spans[i - 1].end)
                        schemaError(pctx, "fields '" + spans[i - 1].name + "' and '" +
                                              spans[i].name + "' overlap");
                }
                desc.materialParams = std::move(mp);
            }
            return desc;
        }

    } // namespace

    uint32_t materialParamComponents(MaterialParamType type) {
        switch (type) {
            case MaterialParamType::Float: return 1;
            case MaterialParamType::Vec2: return 2;
            case MaterialParamType::Vec3: return 3;
            case MaterialParamType::Vec4: return 4;
        }
        return 1;
    }

    uint32_t MaterialParamsDesc::requiredSize() const {
        uint32_t end = 0;
        for (const auto& field : fields) {
            end = std::max(end, field.offset + materialParamComponents(field.type) * 4u);
        }
        return end;
    }

    bool RenderStatePatch::empty() const {
        return !depthEnable && !depthWrite && !depthFunc && !cullMode && !blendEnable &&
               !srcBlend && !dstBlend && !colorWrite && !depthBias && !slopeBias;
    }

    void RenderStatePatch::applyTo(RenderStateDesc& desc) const {
        if (depthEnable) desc.depthEnable = *depthEnable;
        if (depthWrite) desc.depthWrite = *depthWrite;
        if (depthFunc) desc.depthFunc = *depthFunc;
        if (cullMode) desc.cullMode = *cullMode;
        if (blendEnable) desc.blendEnable = *blendEnable;
        if (srcBlend) desc.srcBlend = *srcBlend;
        if (dstBlend) desc.dstBlend = *dstBlend;
        if (colorWrite) desc.colorWrite = *colorWrite;
        if (depthBias) desc.depthBias = *depthBias;
        if (slopeBias) desc.slopeBias = *slopeBias;
    }

    bool parseShaderDescDocument(std::string_view json,
                                 std::string_view rootId,
                                 std::vector<MaterialShaderDesc>& out,
                                 std::string* error) {
        try {
            if (rootId.empty()) schemaError("document", "rootId must not be empty");
            JsonParser parser(json);
            JsonValue root = parser.parse();
            requireKeys(root, {"version", "module", "shaders"}, "shaders.json");
            const auto& version = requiredField(root, "version", "shaders.json");
            if (version.kind != JsonValue::Kind::Number || version.number != 1.0)
                schemaError("shaders.json.version", "unsupported version (expected 1)");
            if (const auto* module = optionalField(root, "module")) {
                const std::string moduleName = stringValue(*module, "shaders.json.module");
                if (rootId != "core" && !moduleName.empty() && moduleName != rootId)
                    schemaError("shaders.json.module", "module '" + moduleName +
                                                             "' does not match root '" +
                                                             std::string(rootId) + "'");
            }
            const auto& shaders = requiredField(root, "shaders", "shaders.json");
            if (shaders.kind != JsonValue::Kind::Array)
                schemaError("shaders.json.shaders", "expected array");
            std::vector<MaterialShaderDesc> parsed;
            parsed.reserve(shaders.array.size());
            std::unordered_set<std::string> names;
            for (size_t i = 0; i < shaders.array.size(); ++i) {
                const std::string ctx = "shaders[" + std::to_string(i) + "]";
                MaterialShaderDesc desc = parseShader(shaders.array[i], rootId);
                if (!names.insert(desc.name).second)
                    schemaError(ctx, "duplicate shader name '" + desc.name + "'");
                parsed.push_back(std::move(desc));
            }
            out = std::move(parsed);
            if (error) error->clear();
            return true;
        } catch (const ParseError& e) {
            if (error) *error = e.what();
            return false;
        } catch (const std::exception& e) {
            if (error) *error = std::string("shaders.json: ") + e.what();
            return false;
        }
    }

    bool ShaderDescRegistry::add(MaterialShaderDesc desc, std::string* error) {
        auto fail = [&](std::string message) {
            if (error) *error = std::move(message);
            return false;
        };
        if (desc.name.empty()) return fail("shader name must not be empty");
        if (desc.rootId == "core") {
            if (!desc.name.starts_with("engine/"))
                return fail("shader '" + desc.name + "': core shaders must use engine/*");
        } else {
            if (desc.name.starts_with("engine/"))
                return fail("shader '" + desc.name + "': modules must not override engine/* shaders");
            if (!desc.name.starts_with(desc.rootId + "/"))
                return fail("shader '" + desc.name + "': module shaders must use '" +
                            desc.rootId + "/*'");
        }
        if (m_descriptors.contains(desc.name))
            return fail("duplicate shader name '" + desc.name + "' (already registered by root '" +
                        m_descriptors.at(desc.name).rootId + "')");
        const std::string name = desc.name;
        m_descriptors.emplace(name, std::move(desc));
        if (error) error->clear();
        return true;
    }

    const MaterialShaderDesc* ShaderDescRegistry::find(std::string_view name) const {
        const auto it = m_descriptors.find(std::string(name));
        return it != m_descriptors.end() ? &it->second : nullptr;
    }

    namespace {
        struct ResolverEntry {
            std::string id;
            std::string ownerModule;
            int priority = 0;
            uint64_t sequence = 0;
            ShaderDescResolverPtr resolver;
        };

        struct ResolverRegistry {
            std::mutex mutex;
            std::vector<ResolverEntry> entries;
            uint64_t nextSequence = 0;
        };

        ResolverRegistry& resolverRegistry() {
            static auto* registry = new ResolverRegistry();
            return *registry;
        }

        void sortResolvers(std::vector<ResolverEntry>& entries) {
            std::stable_sort(entries.begin(), entries.end(),
                             [](const ResolverEntry& a, const ResolverEntry& b) {
                                 if (a.priority != b.priority) return a.priority > b.priority;
                                 return a.sequence < b.sequence;
                             });
        }
    } // namespace

    void registerShaderDescResolver(std::string_view id,
                                    ShaderDescResolverPtr resolver,
                                    int priority,
                                    std::string_view ownerModule) {
        if (id.empty() || !resolver) return;
        const std::string owner = !ownerModule.empty()
                                      ? std::string(ownerModule)
                                      : std::string(core::currentInitializingModuleId());
        auto& reg = resolverRegistry();
        std::lock_guard lock(reg.mutex);
        for (auto& entry : reg.entries) {
            if (entry.id == id) {
                entry.ownerModule = owner;
                entry.priority = priority;
                entry.resolver = std::move(resolver);
                sortResolvers(reg.entries);
                return;
            }
        }
        reg.entries.push_back({std::string(id), owner, priority, reg.nextSequence++, std::move(resolver)});
        sortResolvers(reg.entries);
    }

    bool unregisterShaderDescResolver(std::string_view id) {
        auto& reg = resolverRegistry();
        std::lock_guard lock(reg.mutex);
        const auto it = std::find_if(reg.entries.begin(), reg.entries.end(),
                                     [&](const ResolverEntry& e) { return e.id == id; });
        if (it == reg.entries.end()) return false;
        reg.entries.erase(it);
        return true;
    }

    size_t removeShaderDescResolversForOwner(std::string_view ownerModule) {
        if (ownerModule.empty()) return 0;
        auto& reg = resolverRegistry();
        std::lock_guard lock(reg.mutex);
        const size_t before = reg.entries.size();
        std::erase_if(reg.entries, [&](const ResolverEntry& e) {
            return e.ownerModule == ownerModule;
        });
        return before - reg.entries.size();
    }

    bool resolveShaderDescFromResolvers(const ShaderDescQuery& query, MaterialShaderDesc& out) {
        std::vector<ShaderDescResolverPtr> snapshot;
        {
            auto& reg = resolverRegistry();
            std::lock_guard lock(reg.mutex);
            snapshot.reserve(reg.entries.size());
            for (const auto& entry : reg.entries) snapshot.push_back(entry.resolver);
        }
        for (const auto& resolver : snapshot) {
            if (resolver && resolver->resolve(query, out)) return true;
        }
        return false;
    }

    RenderStateDesc resolveShaderRenderStates(const MaterialShaderDesc& desc,
                                              const std::vector<std::string>& flags,
                                              const PipelineConfig* config) {
        RenderStateDesc state;
        if (desc.hasInlineRenderStates) {
            state = desc.inlineRenderStates;
        } else if (config) {
            if (const auto* preset = config->renderStatePreset(desc.renderStatePreset)) state = *preset;
        }
        for (const auto& variant : desc.variants) {
            const bool matches = std::all_of(variant.when.begin(), variant.when.end(),
                                             [&](const std::string& flag) {
                                                 return std::find(flags.begin(), flags.end(), flag) !=
                                                        flags.end();
                                             });
            if (!matches || !variant.overrideRenderStates) continue;
            if (variant.renderStatesIsPreset) {
                if (config) {
                    if (const auto* preset = config->renderStatePreset(variant.renderStatePreset))
                        state = *preset;
                }
            } else {
                variant.renderStatePatch.applyTo(state);
            }
        }
        return state;
    }

    std::vector<std::string> effectiveShaderDefines(const MaterialShaderDesc& desc,
                                                    const std::vector<std::string>& flags) {
        std::vector<std::string> out;
        auto appendUnique = [&](const std::string& value) {
            if (std::find(out.begin(), out.end(), value) == out.end()) out.push_back(value);
        };
        for (const auto& define : desc.defines) appendUnique(define);
        for (const auto& variant : desc.variants) {
            const bool matches = std::all_of(variant.when.begin(), variant.when.end(),
                                             [&](const std::string& flag) {
                                                 return std::find(flags.begin(), flags.end(), flag) !=
                                                        flags.end();
                                             });
            if (!matches) continue;
            for (const auto& define : variant.defines) appendUnique(define);
        }
        return out;
    }

    const char* textureFallbackName(TextureFallback fallback) {
        switch (fallback) {
            case TextureFallback::White: return "white";
            case TextureFallback::Black: return "black";
            case TextureFallback::FlatNormal: return "flatNormal";
            case TextureFallback::Transparent: return "transparent";
        }
        return "white";
    }
}
