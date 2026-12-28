/**
 * @file main.cpp
 * @brief Lets platformio.ini build a sketch from examples/.
 *
 * Set NOWTREE_EXAMPLE to the name of the example folder.
 * This file is not part of the library.
 */
// A test program has its own setup() and loop().
#ifndef PIO_UNIT_TESTING

#include <Arduino.h>

#ifndef NOWTREE_EXAMPLE
#define NOWTREE_EXAMPLE BasicNode
#endif

// Two steps are needed so that NOWTREE_EXAMPLE is replaced before it is quoted.
#define NOWTREE_QUOTE_TEXT(path) #path
#define NOWTREE_QUOTE(path) NOWTREE_QUOTE_TEXT(path)

// clang-format would add spaces to the path.
// clang-format off
#include NOWTREE_QUOTE(../../examples/NOWTREE_EXAMPLE/NOWTREE_EXAMPLE.ino)
// clang-format on

#endif
