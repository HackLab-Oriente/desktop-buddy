// The portal's form, with what somebody typed put back into it.
#include "setup_page.h"

#undef NDEBUG
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace buddy;

namespace {

bool has(const std::string& page, const char* text) { return page.find(text) != std::string::npos; }

void the_real_page_has_both_places(const std::string& html) {
  const std::string page = setup_page(html, "algo falló", "Casa ñ");
  assert(has(page, ">algo falló</p>"));
  assert(has(page, "value='Casa ñ'"));
  assert(!has(page, "<!--notice-->") && !has(page, "<!--ssid-->"));
}

void nothing_to_say_shows_no_box(const std::string& html) {
  const std::string page = setup_page(html, "", "");
  assert(!has(page, "role='alert'"));
  assert(has(page, "value=''"));
}

// A network name is 32 bytes of anything. This one closes the attribute.
void a_name_cannot_become_markup(const std::string& html) {
  const char* evil = "'><script>alert(1)</script>";
  const std::string page = setup_page(html, join_failure_text(JoinFailure::kPassword, evil, true), evil);
  assert(!has(page, "<script"));
  assert(has(page, "value='&#39;&gt;&lt;script&gt;"));
}

void a_name_that_looks_like_a_marker_stays_text(const std::string& html) {
  const std::string page = setup_page(html, "<!--ssid-->", "<!--notice-->");
  assert(has(page, "&lt;!--ssid--&gt;</p>"));
  assert(has(page, "value='&lt;!--notice--&gt;'"));
}

void a_page_without_markers_is_served_as_it_is() {
  assert(setup_page("<p>hola", "x", "y") == "<p>hola");
  assert(setup_page("", "x", "y").empty());
}

void every_failure_names_the_network() {
  for (const JoinFailure why : {JoinFailure::kUnknown, JoinFailure::kPassword, JoinFailure::kNotFound,
                                JoinFailure::kSecurity})
    for (const bool has_password : {false, true})
      assert(has(join_failure_text(why, "MiRed", has_password), "«MiRed»"));
}

// Leaving the password blank used to blame the router.
void a_missing_password_is_called_that() {
  assert(has(join_failure_text(JoinFailure::kSecurity, "MiRed", false), "pide una contraseña"));
  assert(has(join_failure_text(JoinFailure::kSecurity, "MiRed", true), "no tiene contraseña"));
}

// The page asks until the answer is no longer itself, so only it may carry the
// mark, whatever the network is called.
void only_the_waiting_page_keeps_waiting(const std::string& html) {
  const char* mark = "<meta name='buddy-trying'>";
  const std::string evil = std::string(mark) + "<script>alert(1)</script>";
  assert(has(trying_page("MiRed"), mark));
  assert(!has(joined_page(evil), mark) && !has(joined_page(evil), "<script"));
  assert(!has(setup_page(html, join_failure_text(JoinFailure::kUnknown, evil, true), evil), mark));
  assert(!has(trying_page(evil), "alert(1)</script>"));
}

}  // namespace

int main() {
  std::ifstream file("../components/webui/www/setup.html", std::ios::binary);
  const std::string html((std::istreambuf_iterator<char>(file)), {});
  assert(!html.empty());

  the_real_page_has_both_places(html);
  nothing_to_say_shows_no_box(html);
  a_name_cannot_become_markup(html);
  a_name_that_looks_like_a_marker_stays_text(html);
  a_page_without_markers_is_served_as_it_is();
  every_failure_names_the_network();
  a_missing_password_is_called_that();
  only_the_waiting_page_keeps_waiting(html);
  std::cout << "All setup page tests passed!" << std::endl;
}
