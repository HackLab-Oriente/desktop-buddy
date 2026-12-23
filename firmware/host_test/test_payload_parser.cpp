#include "payload_parser.h"
#include <cassert>
#include <iostream>
#include <string.h>

void test_parse(const char* input, const char* exp_ssid, const char* exp_pass) {
  char buf[256];
  strncpy(buf, input, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';
  
  buddy::setup_payload_t out;
  buddy::parse_setup_payload(buf, &out);
  
  if (strcmp(out.ssid, exp_ssid) != 0) {
    std::cerr << "SSID mismatch. Expected: " << exp_ssid << ", Got: " << out.ssid << std::endl;
    assert(false);
  }
  
  if (strcmp(out.pass, exp_pass) != 0) {
    std::cerr << "Pass mismatch. Expected: " << exp_pass << ", Got: " << out.pass << std::endl;
    assert(false);
  }

}

int main() {
  // Test basic parsing
  test_parse("ssid=RANDOM_SSID&pass=secret", "RANDOM_SSID", "secret");
  
  // Test missing fields
  test_parse("ssid=OpenNet", "OpenNet", "");
  test_parse("pass=secret", "", "secret");
  
  // Test URL encoding with special characters
  test_parse("ssid=My%20Net&pass=My%26Pass%3Dword", "My Net", "My&Pass=word");
  
  // Test out-of-order fields
  test_parse("ssid=Test&pass=123", "Test", "123");
  
  // Test truncation on very long string (one byte more than a WPA password:
  // cut to 63, a pasted 64-digit key was saved as a wrong password)
  char long_payload[256];
  snprintf(long_payload, sizeof(long_payload), "ssid=Test&pass=%s", "1234567890123456789012345678901234567890123456789012345678901234567890"); // 70 characters
  // Expected to truncate at 64 characters + null
  test_parse(long_payload, "Test", "1234567890123456789012345678901234567890123456789012345678901234");
  
  // Test malformed fields
  test_parse("ssid=&pass=123", "", "123");
  test_parse("ssid=Test&", "Test", "");
  test_parse("ssidTestpass123", "", "");
  
  // Test corrupt URL Encoding
  test_parse("ssid=%ZZ&pass=%2", "%ZZ", "%2");
  
  std::cout << "All payload parser tests passed!" << std::endl;
  return 0;
}
