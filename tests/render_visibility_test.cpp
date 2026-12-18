#include "test_main.hpp"
#include "core/XmlReader.hpp"
#include "render/MaterialVariables.hpp"
#include "world/GameObject.hpp"

#include <string>
#include <vector>

TEST_CASE(shadow_casting_graphics_mesh_stays_in_the_color_pass) {
    CHECK(isColorPassGraphicsMesh(true, true));
}

TEST_CASE(shadow_only_material_stays_out_of_the_color_pass) {
    CHECK(render::isColorPassMaterialTemplate("generic:DIFFUSE_TEXTURE:NORMALMAP"));
    CHECK(!render::isColorPassMaterialTemplate("shadow_caster_only"));
    CHECK(!render::isColorPassMaterialTemplate("shadow_caster_only:SKINNED_1WEIGHT"));
}

TEST_CASE(material_alpha_ref_uses_the_authored_scalar) {
    const std::string xml =
        "<materials><material name=\"chainlink\">"
        "<variable name=\"alpha_ref\" type=\"scalar\" value=\"0.06\"/>"
        "</material></materials>";
    const std::vector<uint8_t> bytes(xml.begin(), xml.end());
    auto reader = core::xml::createXmlReader();
    CHECK(reader->loadBuffer(bytes));

    CHECK_EQ(render::materialScalar(reader->root().child("material"), "alpha_ref", 0.5f), 0.06f);
}
