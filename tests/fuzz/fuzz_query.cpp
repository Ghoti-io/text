/**
 * @file
 *
 * libFuzzer harness for what takes a second untrusted input: JSON Schema, JSON
 * Path, JSON Patch, JSON Merge Patch, JSON Pointer, and a YAML document turned
 * into JSON.
 *
 * The first byte picks which. The rest is split at its first newline into the
 * program (a schema, a query, a patch or a pointer) and the document it runs
 * over; for YAML the whole of it is the document.
 *
 * The property is that nothing crashes, leaks or runs away: the library's own
 * limits are what bound the work, so the harness sets them low rather than
 * filtering the inputs that would reach them.
 *
 * Build with: make fuzz-query   Run: make fuzz-run-query
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <ghoti.io/text/json.h>
#include <ghoti.io/text/yaml.h>

namespace {

GTEXT_JSON_Value * parse(const char * bytes, size_t len) {
  GTEXT_JSON_Parse_Options opts = gtext_json_parse_options_default();
  opts.max_depth = 64;
  GTEXT_JSON_Error err{};
  GTEXT_JSON_Value * value = gtext_json_parse(bytes, len, &opts, &err);
  gtext_json_error_free(&err);
  return value;
}

void writeOut(const GTEXT_JSON_Value * value) {
  GTEXT_JSON_Sink sink;
  if (gtext_json_sink_buffer(&sink) != GTEXT_JSON_OK) return;
  GTEXT_JSON_Error err{};
  gtext_json_write_value(&sink, nullptr, value, &err);
  gtext_json_error_free(&err);
  gtext_json_sink_buffer_free(&sink);
}

void schema(const GTEXT_JSON_Value * program, const GTEXT_JSON_Value * doc) {
  GTEXT_JSON_Schema_Options opts = gtext_json_schema_options_default();
  opts.allow_unsupported_keywords = true;
  opts.format = GTEXT_JSON_FORMAT_ASSERT;
  GTEXT_JSON_Error err{};
  GTEXT_JSON_Schema * compiled =
      gtext_json_schema_compile_with_options(program, &opts, &err);
  gtext_json_error_free(&err);
  if (compiled && doc) {
    GTEXT_JSON_Error failed{};
    if (gtext_json_schema_validate(compiled, doc, &failed) != GTEXT_JSON_OK) {
      char pointer[40];
      gtext_json_schema_instance_pointer(
          doc, &failed, pointer, sizeof(pointer));
    }
    gtext_json_error_free(&failed);
  }
  gtext_json_schema_free(compiled);
}

void path(const char * query, size_t len, const GTEXT_JSON_Value * doc) {
  GTEXT_JSON_Error err{};
  GTEXT_JSON_Path * compiled =
      gtext_json_path_compile(query, len, nullptr, &err);
  gtext_json_error_free(&err);
  if (compiled && doc) {
    gtext_json_path_set_max_work(compiled, 100000);
    GTEXT_JSON_Path_Result result{};
    gtext_json_path_select_paths(compiled, doc, &result);
    gtext_json_path_result_free(&result);
  }
  gtext_json_path_free(compiled);
}

void yaml(const char * bytes, size_t len) {
  GTEXT_YAML_Error err{};
  GTEXT_YAML_Document * doc = gtext_yaml_parse(bytes, len, nullptr, &err);
  gtext_yaml_error_free(&err);
  if (!doc) return;
  GTEXT_YAML_Error failed{};
  GTEXT_JSON_Value * json = nullptr;
  gtext_yaml_to_json(doc, &json, &failed);
  gtext_yaml_error_free(&failed);
  gtext_json_free(json);
  const GTEXT_YAML_Node * root = gtext_yaml_document_root(doc);
  if (root) gtext_yaml_node_clone(doc, root);
  gtext_yaml_free(doc);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  if (size < 2 || size > 2048) return 0;
  const int mode = data[0] % 6;
  const char * bytes = reinterpret_cast<const char *>(data) + 1;
  size--;

  if (mode == 5) {
    yaml(bytes, size);
    return 0;
  }

  const char * newline =
      static_cast<const char *>(std::memchr(bytes, '\n', size));
  const size_t head = newline ? static_cast<size_t>(newline - bytes) : size;
  const char * rest = newline ? newline + 1 : bytes + size;
  const size_t tail = size - head - (newline ? 1 : 0);

  GTEXT_JSON_Value * doc = parse(rest, tail);
  if (mode == 1) {
    path(bytes, head, doc);
  }
  else if (mode == 4) {
    gtext_json_pointer_get(doc, bytes, head);
  }
  else {
    GTEXT_JSON_Value * program = parse(bytes, head);
    if (program && mode == 0) {
      schema(program, doc);
    }
    else if (program && doc) {
      GTEXT_JSON_Error err{};
      if (mode == 2) {
        gtext_json_patch_apply_with_limit(doc, program, 1 << 16, &err);
      }
      else {
        gtext_json_merge_patch(doc, program, &err);
      }
      gtext_json_error_free(&err);
      writeOut(doc);
    }
    gtext_json_free(program);
  }
  gtext_json_free(doc);
  return 0;
}
