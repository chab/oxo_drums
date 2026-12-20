#include "TestFramework.hpp"

#include "../StepsEngineCore/EngineCore.hpp"

OXO_TEST(EngineCoreHeaderCompiles) {
    OXO_EXPECT_EQ(oxo::engine::kEngineCoreVersion, 1);
}

int main() {
    return oxo::test::RunAllTests();
}
