#pragma once
// The body of a Messages request, apart from the transport so that
// host_test/test_brain_request.cpp can read it back.

#include <string>
#include <vector>

namespace buddy {

// `faces` become the only emotions the API lets the reply name. Empty when
// there is no memory for it.
std::string build_request(const std::string& model, const std::string& character,
                          const std::vector<std::string>& faces,
                          const std::string& user_text);

}  // namespace buddy
