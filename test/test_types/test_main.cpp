/**
 * @file test_main.cpp
 * @brief Checks addresses, groups and the texts of the enums.
 */
#include <NowTree.h>
#include <string.h>
#include <unity.h>

using nowtree::MacAddress;

void setUp() {}
void tearDown() {}

void test_address_as_text() {
  const MacAddress address = {{0x24, 0x6F, 0x28, 0x01, 0x0A, 0xFF}};
  char text[nowtree::kMacTextBytes];
  address.toText(text);
  TEST_ASSERT_EQUAL_STRING("24:6F:28:01:0A:FF", text);
}

void test_address_zero() {
  TEST_ASSERT_TRUE(MacAddress{}.isZero());
  const MacAddress last = {{0, 0, 0, 0, 0, 1}};
  TEST_ASSERT_FALSE(last.isZero());
}

void test_address_order() {
  const MacAddress low = {{0x01, 0, 0, 0, 0, 0xFF}};
  const MacAddress high = {{0x80, 0, 0, 0, 0, 0}};
  TEST_ASSERT_TRUE(low == low);
  TEST_ASSERT_TRUE(low != high);
  TEST_ASSERT_TRUE(low < high);
  TEST_ASSERT_FALSE(high < low);
  TEST_ASSERT_FALSE(low < low);
}

void test_groups() {
  TEST_ASSERT_EQUAL_HEX32(0x00000001u, nowtree::group(0));
  TEST_ASSERT_EQUAL_HEX32(0x80000000u, nowtree::group(31));
  TEST_ASSERT_EQUAL_HEX32(nowtree::kNoGroups, nowtree::group(32));
  TEST_ASSERT_EQUAL_HEX32(0x00000084u, nowtree::group(2) | nowtree::group(7));
}

/** @brief Checks that each value from 0 to last has its own text, and the next one has not. */
template <typename Enum>
void expectTexts(Enum last, const char* unknown) {
  const int count = static_cast<int>(last) + 1;
  for (int i = 0; i < count; ++i) {
    const char* text = nowtree::toString(static_cast<Enum>(i));
    TEST_ASSERT_TRUE(strcmp(text, unknown) != 0);
    for (int j = 0; j < i; ++j) {
      TEST_ASSERT_TRUE(strcmp(text, nowtree::toString(static_cast<Enum>(j))) != 0);
    }
  }
  TEST_ASSERT_EQUAL_STRING(unknown, nowtree::toString(static_cast<Enum>(count)));
}

void test_every_value_has_a_text() {
  expectTexts(nowtree::Error::NotSupported, "Unknown error.");
  expectTexts(nowtree::LogLevel::Debug, "unknown");
  expectTexts(nowtree::PowerSource::Battery, "unknown");
  expectTexts(nowtree::NodeState::ChangingChannel, "unknown");
  expectTexts(nowtree::RootState::Replaced, "unknown");
  expectTexts(nowtree::Delivery::Cancelled, "unknown");
  expectTexts(nowtree::DiagnosticType::LargeStatusBlocked, "unknown");
  expectTexts(nowtree::DiagnosticReason::TableFull, "unknown");
  expectTexts(nowtree::DisconnectReason::WeakSignal, "unknown");
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_address_as_text);
  RUN_TEST(test_address_zero);
  RUN_TEST(test_address_order);
  RUN_TEST(test_groups);
  RUN_TEST(test_every_value_has_a_text);
  return UNITY_END();
}
