#include "TestFramework.hpp"

#include "../EngineCore/EngineCore.hpp"

OXO_TEST(EngineCoreHeaderCompiles) {
    OXO_EXPECT_EQ(oxo::sampler::kEngineCoreVersion, 1);
}

int main(int argc, char **argv) {
    return oxo::test::RunAllTests(argc > 1 ? argv[1] : nullptr);
}
