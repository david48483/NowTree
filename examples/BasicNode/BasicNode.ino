// The smallest program that includes NowTree. It prints the library version.
#include <Arduino.h>
#include <NowTree.h>

void setup() {
  Serial.begin(115200);
  Serial.println("NowTree " NOWTREE_VERSION);
}

void loop() {}
