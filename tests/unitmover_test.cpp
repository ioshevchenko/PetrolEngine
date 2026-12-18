// <movers> parsing. The numbers here are the real values from the mover fixture; all
// mover-declaring units in the corpus carry byte-identical values.
// size.x is the DIAMETER and size.z the FULL height.
#include "test_main.hpp"
#include "world/PhysicsBodyReference.hpp"
#include "core/XmlReader.hpp"
#include "core/Math/Hash64.hpp"

#include "core/Idstring.hpp"
#include "physics/CharacterMover.hpp"

#include <cmath>
#include <string>


TEST_CASE(physics_body_collision_object_is_also_its_reference) {
    const std::string xml = R"(<body name="mover_blocker" keyframed="true">
        <object name="c_mover_blocker" collision_type="box"/>
    </body>)";
    const auto reader = core::xml::createXmlReader();
    CHECK(reader->loadBuffer(std::span(reinterpret_cast<const uint8_t*>(xml.data()), xml.size())));
    CHECK_EQ(world::physicsBodyReferenceName(reader->root()), std::string("c_mover_blocker"));
}

TEST_CASE(physics_body_reference_is_first_object_in_authored_order) {
    const std::string xml = R"(<body><object name="a_body"/>
        <object name="c_body" collision_type="box"/><object name="later_locator"/>
    </body>)";
    const auto reader = core::xml::createXmlReader();
    CHECK(reader->loadBuffer(std::span(reinterpret_cast<const uint8_t*>(xml.data()), xml.size())));
    CHECK_EQ(world::physicsBodyReferenceName(reader->root()), std::string("a_body"));
}

