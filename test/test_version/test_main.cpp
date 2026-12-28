/**
 * @file test_main.cpp
 * @brief Checks that the public header compiles and has a valid version.
 */
#include <NowTree.h>
#include <stdio.h>
#include <unity.h>

void setUp() {}
void tearDown() {}

/** @brief The version must have three numbers, like "0.1.0". */
void test_version_has_three_numbers() {
  int major = -1;
  int minor = -1;
  int patch = -1;
  char extra = '\0';
  TEST_ASSERT_EQUAL_INT(3, sscanf(NOWTREE_VERSION, "%d.%d.%d%c", &major, &minor, &patch, &extra));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_version_has_three_numbers);
  return UNITY_END();
}
