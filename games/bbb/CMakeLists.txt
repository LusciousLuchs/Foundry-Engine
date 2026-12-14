# Boots, Beans, and Bullets. The rules/crypto core is pure C++ and builds natively; the game executable (Windows/Vulkan) comes later.
add_library(bbb_core STATIC src/core/Crypto.cpp src/core/Intel.cpp)
target_include_directories(bbb_core PUBLIC src/core)
target_link_libraries(bbb_core PUBLIC foundry_core)
if(FOUNDRY_BUILD_TESTS)
  add_executable(bbb_tests tests/crypto_tests.cpp)
  target_link_libraries(bbb_tests PRIVATE bbb_core)
  add_test(NAME bbb_tests COMMAND bbb_tests)
endif()
