/******************************************************************************
 * Copyright 2026 The Waytous Authors. All Rights Reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *****************************************************************************/
/* Question 1 of the IDL-first spike: can a program of our own parse a .idl
 * with the vendored idlc AST and read out structs, member names, member types,
 * sequence-ness and nested structs?
 *
 * Everything used here comes from the Cyclone IDL library that ships with the
 * vendored tree (libcycloneddsidl.so, exported as CycloneDDS::idl), i.e. the
 * "internal AST API" declared under src/idl/include/idl/. No generator of idlc
 * is involved.
 *
 * Two properties of that API shape this program:
 *   - The headers are plain C without extern "C" guards, so a C++ consumer has
 *     to wrap the includes (see below).
 *   - The parser has no #include support at all: idlc expands includes with an
 *     embedded mcpp run before it calls idl_parse. This program therefore runs
 *     the system preprocessor over the file first when it sees an #include.
 */

extern "C" {
#include "idl/file.h"
#include "idl/heap.h"
#include "idl/processor.h"
}

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_structs = 0;
int g_members = 0;
int g_sequence_members = 0;
int g_struct_members = 0;
int g_enum_members = 0;

std::string scoped_name(const idl_node_t *node)
{
  std::vector<std::string> parts;
  for (const idl_node_t *n = node; n != nullptr; n = n->parent) {
    const char *id = idl_identifier(n);
    if (id != nullptr && *id != '\0') {
      parts.insert(parts.begin(), std::string(id));
    }
  }
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i != 0) {
      out += "::";
    }
    out += parts[i];
  }
  return out;
}

const char *primitive_name(idl_type_t type)
{
  switch (type) {
    case IDL_BOOL: return "boolean";
    case IDL_CHAR: return "char";
    case IDL_WCHAR: return "wchar";
    case IDL_OCTET: return "octet";
    case IDL_SHORT: return "short";
    case IDL_USHORT: return "unsigned short";
    case IDL_LONG: return "long";
    case IDL_ULONG: return "unsigned long";
    case IDL_LLONG: return "long long";
    case IDL_ULLONG: return "unsigned long long";
    case IDL_INT8: return "int8";
    case IDL_UINT8: return "uint8";
    case IDL_INT16: return "int16";
    case IDL_UINT16: return "uint16";
    case IDL_INT32: return "int32";
    case IDL_UINT32: return "uint32";
    case IDL_INT64: return "int64";
    case IDL_UINT64: return "uint64";
    case IDL_FLOAT: return "float";
    case IDL_DOUBLE: return "double";
    case IDL_LDOUBLE: return "long double";
    default: return nullptr;
  }
}

std::string type_text(const idl_type_spec_t *spec)
{
  if (spec == nullptr) {
    return "<null>";
  }
  if (idl_is_sequence(spec)) {
    const idl_sequence_t *seq = reinterpret_cast<const idl_sequence_t *>(spec);
    std::string inner = type_text(seq->type_spec);
    if (seq->maximum != 0) {
      return "sequence<" + inner + ", " + std::to_string(seq->maximum) + ">";
    }
    return "sequence<" + inner + ">";
  }
  if (idl_is_string(spec)) {
    uint32_t bound = idl_bound(spec);
    return bound != 0 ? "string<" + std::to_string(bound) + ">" : "string";
  }
  if (idl_is_wstring(spec)) {
    return "wstring";
  }
  if (idl_is_typedef(spec)) {
    return "typedef " +
           scoped_name(reinterpret_cast<const idl_node_t *>(spec));
  }
  const char *prim = primitive_name(idl_type(spec));
  if (prim != nullptr) {
    return std::string(prim);
  }
  return scoped_name(reinterpret_cast<const idl_node_t *>(spec));
}

const char *extensibility_text(const idl_node_t *node)
{
  if (idl_is_extensible(node, IDL_APPENDABLE)) {
    return "appendable";
  }
  if (idl_is_extensible(node, IDL_MUTABLE)) {
    return "mutable";
  }
  return "final";
}

void dump_definition(const idl_node_t *node, int depth);

void dump_module(const idl_module_t *module, int depth)
{
  std::printf("%*smodule %s\n", depth * 2, "",
              scoped_name(reinterpret_cast<const idl_node_t *>(module)).c_str());
  for (const idl_node_t *def =
         reinterpret_cast<const idl_node_t *>(module->definitions);
       def != nullptr; def = reinterpret_cast<const idl_node_t *>(idl_next(def))) {
    dump_definition(def, depth + 1);
  }
}

void dump_struct(const idl_struct_t *structure, int depth)
{
  ++g_structs;
  std::printf("%*sstruct %s [%s]\n", depth * 2, "",
              scoped_name(reinterpret_cast<const idl_node_t *>(structure)).c_str(),
              extensibility_text(reinterpret_cast<const idl_node_t *>(structure)));

  for (const idl_member_t *member = structure->members; member != nullptr;
       member = reinterpret_cast<const idl_member_t *>(idl_next(member))) {
    for (const idl_declarator_t *declarator = member->declarators;
         declarator != nullptr;
         declarator = reinterpret_cast<const idl_declarator_t *>(
           idl_next(declarator))) {
      const char *flags = "";
      if (idl_is_sequence(member->type_spec)) {
        ++g_sequence_members;
        flags = " (sequence)";
      } else if (idl_is_struct(member->type_spec)) {
        ++g_struct_members;
        flags = " (struct)";
      } else if (idl_is_enum(member->type_spec)) {
        ++g_enum_members;
        flags = " (enum)";
      }
      ++g_members;
      std::printf("%*s%s : %s%s%s\n", (depth + 1) * 2, "",
                  idl_identifier(declarator), type_text(member->type_spec).c_str(),
                  flags,
                  idl_is_optional(reinterpret_cast<const idl_node_t *>(member))
                    ? " @optional"
                    : "");
    }
  }
}

void dump_definition(const idl_node_t *node, int depth)
{
  if (idl_is_module(node)) {
    dump_module(reinterpret_cast<const idl_module_t *>(node), depth);
  } else if (idl_is_struct(node)) {
    dump_struct(reinterpret_cast<const idl_struct_t *>(node), depth);
  } else if (idl_is_enum(node)) {
    std::printf("%*senum %s\n", depth * 2, "", scoped_name(node).c_str());
  } else if (idl_is_typedef(node) || idl_is_union(node) || idl_is_bitmask(node)) {
    std::printf("%*s%s %s\n", depth * 2, "", idl_construct(node),
                scoped_name(node).c_str());
  } else {
    std::printf("%*s%s (not inspected by this spike)\n", depth * 2, "",
                idl_construct(node));
  }
}

bool read_stream(FILE *f, std::string *out)
{
  char buf[4096];
  size_t n;

  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    out->append(buf, n);
  }
  return true;
}

bool read_file(const char *path, std::string *out)
{
  FILE *f = std::fopen(path, "rb");
  bool ok;

  if (f == nullptr) {
    std::fprintf(stderr, "cannot open %s\n", path);
    return false;
  }
  ok = read_stream(f, out);
  std::fclose(f);
  return ok;
}

/* The idl parser only understands #line and #pragma keylist; includes are
 * expanded by idlc before parsing, so an external consumer has to do the same
 * or hand in an already flattened translation unit. */
bool has_include_directive(const std::string &text)
{
  size_t pos = 0;

  while (pos < text.size()) {
    size_t eol = text.find('\n', pos);
    if (eol == std::string::npos) {
      eol = text.size();
    }
    size_t i = pos;
    while (i < eol && (text[i] == ' ' || text[i] == '\t')) {
      ++i;
    }
    if (i < eol && text[i] == '#') {
      size_t j = i + 1;
      while (j < eol && std::isalpha(static_cast<unsigned char>(text[j]))) {
        ++j;
      }
      if (text.compare(i + 1, j - i - 1, "include") == 0) {
        return true;
      }
    }
    pos = eol + 1;
  }
  return false;
}

bool preprocess(const char *path, std::string *out)
{
  std::string cmd = std::string("cpp -P -x c \"") + path + "\" 2>/dev/null";
  FILE *pipe = popen(cmd.c_str(), "r");
  int status;

  if (pipe == nullptr) {
    return false;
  }
  read_stream(pipe, out);
  status = pclose(pipe);
  return status == 0;
}

}  // namespace

int main(int argc, char **argv)
{
  idl_pstate_t *pstate = nullptr;
  idl_retcode_t ret;
  std::string text;
  uint32_t flags = IDL_FLAG_EXTENDED_DATA_TYPES | IDL_FLAG_ANONYMOUS_TYPES |
                   IDL_FLAG_ANNOTATIONS;

  if (argc != 2) {
    std::fprintf(stderr, "usage: %s <file.idl>\n", argv[0]);
    return 2;
  }
  if (!read_file(argv[1], &text)) {
    return 2;
  }
  if (has_include_directive(text)) {
    std::string expanded;
    if (!preprocess(argv[1], &expanded) || expanded.empty()) {
      std::fprintf(stderr, "cpp failed on %s\n", argv[1]);
      return 1;
    }
    std::printf("preprocessed %s with cpp -P (%zu -> %zu bytes)\n", argv[1],
                text.size(), expanded.size());
    text.swap(expanded);
  }

  ret = idl_create_pstate(flags, nullptr, &pstate);
  if (ret != IDL_RETCODE_OK) {
    std::fprintf(stderr, "idl_create_pstate: retcode %d\n", (int)ret);
    return 1;
  }

  ret = idl_parse_string(pstate, text.c_str());
  if (ret != IDL_RETCODE_OK) {
    std::fprintf(stderr, "idl_parse_string(%s): retcode %d\n", argv[1], (int)ret);
    idl_delete_pstate(pstate);
    return 1;
  }
  if (pstate->root == nullptr) {
    std::fprintf(stderr, "%s produced an empty translation unit\n", argv[1]);
    idl_delete_pstate(pstate);
    return 1;
  }

  std::printf("translation unit: %s\n", argv[1]);
  /* pstate->root is the first definition of the translation unit proper; the
   * builtin annotation nodes that precede it in pstate->builtin_root are
   * already skipped, and the remaining definitions form a ->next chain. */
  for (const idl_node_t *def = pstate->root; def != nullptr;
       def = reinterpret_cast<const idl_node_t *>(idl_next(def))) {
    dump_definition(def, 0);
  }
  std::printf("SUMMARY structs=%d members=%d sequence_members=%d "
              "struct_members=%d enum_members=%d\n",
              g_structs, g_members, g_sequence_members, g_struct_members,
              g_enum_members);

  idl_delete_pstate(pstate);
  return 0;
}
