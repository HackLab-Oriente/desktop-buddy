#pragma once
// The body of a Messages request, apart from the transport so that
// host_test/test_brain_request.cpp can read it back.

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "cJSON.h"

namespace buddy {

// The names travel with every question, in the same internal RAM the pack's
// character is capped for. 64 faces of 48 bytes would be three times that cap.
constexpr size_t kMaxFacesBytes = 256;

// Leaves the first names that fit, as they are written in the request. Returns
// how many it took out.
size_t fit_faces(std::vector<std::string>& faces);

struct CJsonFree {
  void operator()(char* text) const { cJSON_free(text); }
};
// Not a std::string, which would copy the whole conversation to internal RAM.
using JsonText = std::unique_ptr<char, CJsonFree>;

// What a question of the owner's carries besides the words. Any other question goes
// without it, and then the schema has no room for an action.
struct OwnerTurn {
  std::vector<std::string> actions;   // the names it may use
  std::string prompt;                 // how, and what is going on here
};

// `faces` are the emotions the API is told to choose from. `messages` is what
// Talk::ask() gives. `owner` is null when the question is not the owner's. Null when
// there is no memory for it.
JsonText build_request(const std::string& model, const std::string& character,
                       const std::vector<std::string>& faces, const cJSON* messages,
                       const OwnerTurn* owner = nullptr);

}  // namespace buddy
