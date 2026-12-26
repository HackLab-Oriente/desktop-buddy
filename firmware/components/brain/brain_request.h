#pragma once
// The body of a Messages request, apart from the transport so that
// host_test/test_brain_request.cpp can read it back.

#include <cstddef>
#include <string>
#include <vector>

namespace buddy {

// The names travel with every question, in the same internal RAM the pack's
// character is capped for. 64 faces of 48 bytes would be three times that cap,
// and 512 of them beside a full character left an S3 with 1.4 KB.
constexpr size_t kMaxFacesBytes = 256;

// Leaves the first names that fit, as they are written in the request. Returns
// how many it took out.
size_t fit_faces(std::vector<std::string>& faces);

// `faces` are the emotions the API is told to choose from.
std::string build_request(const std::string& model, const std::string& character,
                          const std::vector<std::string>& faces,
                          const std::string& user_text);

}  // namespace buddy
