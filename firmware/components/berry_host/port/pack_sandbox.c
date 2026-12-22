#include "pack_sandbox.h"

#include <string.h>

#include "be_class.h"
#include "be_map.h"
#include "be_string.h"

// `bytes` maps any address, and both it and an open file hold a raw pointer
// that a script can index: enough to read and write the whole memory, API key
// and WiFi password included. BE_USE_FILE_SYSTEM only removes the module, not
// open(). No pack uses either. A global of the same name hides the builtin,
// and the `global` module that could undo that is compiled out.
void pack_sandbox_init(bvm* vm) {
  static const char* const kHidden[] = {"bytes", "open"};
  for (size_t i = 0; i < sizeof kHidden / sizeof *kHidden; i++) {
    be_pushnil(vm);
    be_setglobal(vm, kHidden[i]);
    be_pop(vm, 1);
  }
}

// Checks that Berry lacks. redirects.txt points one call in one source here.
//
// They do not make Berry a security boundary: a tostring(), == or deinit()
// that changes the container being walked can still read freed memory. A pack
// from a stranger is not safe to run.

// Iterators store whatever `self` claims to hold and use it unchecked later:
// list.iter(5)() read address 5.
bbool buddy_list_setupval(bvm* vm, int index, int pos) {
  if (pos == 0 && !be_islist(vm, -1)) be_raise(vm, "type_error", "not a list");
  return be_setupval(vm, index, pos);
}

bbool buddy_map_setupval(bvm* vm, int index, int pos) {
  if (pos == 0 && !be_ismap(vm, -1)) be_raise(vm, "type_error", "not a map");
  return be_setupval(vm, index, pos);
}

// A range adds its increment to its lower bound whatever that is, a list's
// address included.
bbool buddy_range_setupval(bvm* vm, int index, int pos) {
  if (!be_isint(vm, -1)) be_raise(vm, "type_error", "not a range");
  return be_setupval(vm, index, pos);
}

// A map iterator is a pointer into the slots, which move when the map grows or
// shrinks. One from before the move ends the loop instead of reading them.
bmapnode* buddy_map_next(bmap* map, bmapiter* iter) {
  if (*iter) {
    const size_t offset = (size_t)((const char*)*iter - (const char*)map->slots);
    if (offset >= map->size * sizeof(bmapnode) || offset % sizeof(bmapnode)) return NULL;
  }
  return be_map_next(map, iter);
}

// string.toupper() and others return the whole buffer after filling only part
// of it, and the rest is whatever was in that memory before.
bstring* buddy_newlongstr(bvm* vm, const char* data, size_t len) {
  bstring* s = be_newlongstr(vm, data, len);
  if (!data) memset((char*)str(s), 0, len);
  return s;
}

// Only `x.('.p') = v` in a script gets here. Berry's own natives keep their
// data in members with a leading dot and trust its type.
bbool buddy_script_setmember(bvm* vm, binstance* obj, bstring* name, bvalue* src) {
  if (*str(name) == '.') be_raise(vm, "attribute_error", "private member");
  return be_instance_setmember(vm, obj, name, src);
}

// compile(path, 'file') opened any path.
int buddy_script_loadmode(bvm* vm, const char* name, bbool islocal) {
  (void)name, (void)islocal;
  be_raise(vm, "io_error", "compile() takes text here, not files");
  return BE_IO_ERROR;
}
