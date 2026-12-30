#pragma once
// What Home Assistant is sent and what it answers, apart from the transport.
// https://developers.home-assistant.io/docs/intent_conversation_api

#include <string>

#include "home.h"

namespace buddy {

std::string home_request(const std::string& sentence, const std::string& language);

// Of an answer that came whole, with a 200.
HomeAnswer home_answer(const char* json);

}  // namespace buddy
