# Ghoti.io Text

Read, change and write JSON, CSV, YAML, TOML and INI files from C. All five
work the same way: parse a file or a buffer, walk the result, free it. When a
file is wrong, you get a message with the line and column.

It is written in C17, works from C++, and is part of the
[Ghoti.io suite](https://github.com/Ghoti-io/suite). For HTML, XML and CSS, see
[Ghoti.io Markup](https://github.com/Ghoti-io/markup).

**Contents:** [A first look](#a-first-look) · [Get it](#get-it) · [What's in the box](#whats-in-the-box) · [More examples](#more-examples) · [Good to know](#good-to-know) · [Learn more](#learn-more) · [Platforms](#platforms-and-status) · [Working on Text](#working-on-text)

## A first look

Given this `config.json`:

```json
{ "name": "ghoti", "port": 8080 }
```

this program, `show.c`, reads it:

```c
#include <ghoti.io/text/json.h>
#include <stdio.h>

int main(void) {
  GTEXT_JSON_Error err = {0};
  GTEXT_JSON_Value * config = gtext_json_parse_file("config.json", NULL, &err);
  if (!config) {
    fprintf(stderr, "config.json:%d:%d: %s\n", err.line, err.col, err.message);
    gtext_json_error_free(&err);
    return 1;
  }

  // Keys are given with their length: "port" is 4 bytes.
  int64_t port = 0;
  if (gtext_json_get_i64(gtext_json_object_get(config, "port", 4), &port)
      == GTEXT_JSON_OK) {
    printf("port is %d\n", (int)port);
  }

  gtext_json_free(config);
  return 0;
}
```

It prints `port is 8080`. With a comma missing from the file, it prints where
the problem is instead.

## Get it

Text comes with the Ghoti.io suite. Follow the
[suite's instructions](https://github.com/Ghoti-io/suite) to build and install
the libraries, then compile your program with:

```bash
cc -o show show.c $(pkg-config --cflags --libs ghoti.io-text-0)
```

The suite's "Use a library in your program" section covers the setup this
command needs.

## What's in the box

### Formats

| Format | Header | What it reads and writes |
| --- | --- | --- |
| JSON | [`json.h`](include/ghoti.io/text/json.h) | Standard JSON. Comments, trailing commas and the rest of JSON5 are options. |
| CSV | [`csv.h`](include/ghoti.io/text/csv.h) | Standard CSV, with options for other separators, quotes, comments and uneven rows. |
| YAML | [`yaml.h`](include/ghoti.io/text/yaml.h) | YAML 1.2, including files that hold several documents. YAML 1.1 rules are an option. |
| TOML | [`toml.h`](include/ghoti.io/text/toml.h) | TOML 1.0. Reading TOML 1.1 is an option. |
| INI | [`ini.h`](include/ghoti.io/text/ini.h) | Seven kinds: desktop entries, generic, Git config, EditorConfig, systemd, Python `configparser` and Windows. |

### Beyond reading and writing

| I want to... | Start with |
| --- | --- |
| Fetch one value from deep inside a JSON document | `gtext_json_pointer_get()` |
| Select many values with a query such as `$.items[*].name` | `gtext_json_path_query()` |
| Check a JSON or YAML file against a JSON Schema | `gtext_json_schema_validate()`, `gtext_yaml_validate()` |
| Apply a JSON Patch or Merge Patch | `gtext_json_patch_apply()`, `gtext_json_merge_patch()` |
| Turn YAML or TOML into JSON, or JSON into TOML | `gtext_yaml_to_json()`, `gtext_toml_to_json()`, `gtext_json_to_toml()` |
| Read JSON, CSV or YAML that arrives in pieces | `gtext_json_reader_new()`, `gtext_csv_reader_new()`, `gtext_yaml_reader_new()` |
| Read many JSON values from one file, such as NDJSON | the `records` option in `GTEXT_JSON_Parse_Options` |

## More examples

### Change a JSON file

```c
#include <ghoti.io/text/json.h>
#include <stdio.h>

int main(void) {
  GTEXT_JSON_Error err = {0};
  GTEXT_JSON_Value * config = gtext_json_parse_file("config.json", NULL, &err);
  if (!config) {
    fprintf(stderr, "config.json:%d:%d: %s\n", err.line, err.col, err.message);
    gtext_json_error_free(&err);
    return 1;
  }

  int status = 0;
  GTEXT_JSON_Value * port = gtext_json_new_number_i64(9090);
  if (gtext_json_object_put(config, "port", 4, port) != GTEXT_JSON_OK) {
    fprintf(stderr, "could not set the port\n");
    gtext_json_free(port);
    status = 1;
  }
  else {
    GTEXT_JSON_Write_Options opts = gtext_json_write_options_default();
    opts.pretty = true;
    if (gtext_json_write_file("config.json", config, &opts, &err)
        != GTEXT_JSON_OK) {
      fprintf(stderr, "could not save: %s\n", err.message);
      gtext_json_error_free(&err);
      status = 1;
    }
  }

  gtext_json_free(config);
  return status;
}
```

The new file replaces the old one in a single step, so a crash halfway through
does not leave you with half a file.

### Read a CSV by column name

With this `people.csv`:

```
name,city
Ada,London
Grace,New York
```

```c
#include <ghoti.io/text/csv.h>
#include <stdio.h>

int main(void) {
  // The first row is data unless you say it holds the column names.
  GTEXT_CSV_Parse_Options opts = gtext_csv_parse_options_default();
  opts.dialect.treat_first_row_as_header = true;

  GTEXT_CSV_Error err = {0};
  GTEXT_CSV_Table * people = gtext_csv_parse_file("people.csv", &opts, &err);
  if (!people) {
    fprintf(stderr, "people.csv: %s\n", err.message);
    gtext_csv_error_free(&err);
    return 1;
  }

  size_t city = 0;
  if (gtext_csv_header_index(people, "city", &city) == GTEXT_CSV_OK) {
    for (size_t row = 0; row < gtext_csv_row_count(people); row++) {
      size_t length = 0;
      const char * text = gtext_csv_field(people, row, city, &length);
      printf("%.*s\n", (int)length, text);
    }
  }

  gtext_csv_free_table(people);
  return 0;
}
```

### Read a YAML setting

```c
#include <ghoti.io/text/yaml.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const char * source = "name: ghoti\nport: 8080\n";

  GTEXT_YAML_Error err = {0};
  GTEXT_YAML_Document * doc =
      gtext_yaml_parse_safe(source, strlen(source), &err);
  if (!doc) {
    fprintf(stderr, "%d:%d: %s\n", err.line, err.col, err.message);
    gtext_yaml_error_free(&err);
    return 1;
  }

  const GTEXT_YAML_Node * root = gtext_yaml_document_root(doc);
  const GTEXT_YAML_Node * port = gtext_yaml_mapping_get(root, "port");
  int64_t number = 0;
  if (port && gtext_yaml_node_as_int(port, &number)) {
    printf("port is %d\n", (int)number);
  }

  gtext_yaml_free(doc);
  return 0;
}
```

There are more programs in [`examples/`](examples/README.md).

## Good to know

- **`NULL` options mean the defaults.** To change one, start from the format's
  `..._options_default()` function and edit the fields you care about.
- **The document owns what it gives you.** Strings and values you read from it
  are valid until you free it. Copy anything you need to keep.
- **Strings come with a length.** Print them with `%.*s`, as above, because they
  may contain zero bytes.
- **Free an error after a failure.** `gtext_json_error_free()` and its
  counterparts release the extra detail an error can carry.
- **Set a size limit for input you don't trust.** `max_total_bytes` in the parse
  options is the limit. JSON and YAML default to 64 MiB and CSV to 1 GiB, but
  TOML and INI have no limit until you set one. For YAML,
  `gtext_yaml_parse_safe()` uses tighter limits throughout.
- **Repeated names in JSON are an error by default.** The `dupkeys` option can
  keep the first, the last or all of them.
- **`yes` is a string in YAML.** So is `0755`. Those were a boolean and a number
  in YAML 1.1, and the 1.1 option brings that back.

## Learn more

| Format | How to call it | Exactly what it accepts |
| --- | --- | --- |
| JSON | [JSON guide](documentation/modules/JSON.md) | [JSON format](documentation/formats/json.md) |
| CSV | [CSV guide](documentation/modules/CSV.md) | [CSV format](documentation/formats/csv.md) |
| YAML | [YAML guide](documentation/modules/YAML.md) | [YAML format](documentation/formats/yaml.md) |
| TOML | [TOML guide](documentation/modules/TOML.md) | [TOML format](documentation/formats/toml.md) |
| INI | [INI guide](documentation/modules/INI.md) | [INI format](documentation/formats/ini.md) |

[Formats](documentation/formats/formats.md) lists the specifications and how
each parser is tested against them, and
[Comparison](documentation/formats/comparison.md) sets them beside other
libraries. For the full reference, run `make docs` and open
`docs/html/index.html`.

## Platforms and status

Text has not had its first release, so its API can still change.

| Platform | State |
| --- | --- |
| Linux | The main platform, tested with every change |
| Windows | Built with MinGW; the tests pass there, but are run less often than on Linux |
| macOS | Has build support, but no confirmed test results |

## Working on Text

Text needs [CUtil](https://github.com/Ghoti-io/cutil),
[Chron](https://github.com/Ghoti-io/chron) (dates and times),
[Unicode](https://github.com/Ghoti-io/unicode) and
[Regex](https://github.com/Ghoti-io/regex). The suite installs them for you. The
tests also need [GoogleTest](https://github.com/google/googletest), and the
fuzzers need Clang.

From the directory that holds `suite/` and `libs/`, after a local install:

```bash
export PKG_CONFIG_PATH="$PWD/.local/share/pkgconfig"
make -C libs/text test PREFIX="$PWD/.local"
```

| Command | What it does |
| --- | --- |
| `make test` | Runs the tests |
| `make conformance` | Runs the YAML parser against yaml-test-suite |
| `make conformance-json` | Runs the JSON parser against JSONTestSuite |
| `make conformance-csv` | Runs the CSV parser against csv-spectrum |
| `make conformance-toml` | Runs the TOML parser against toml-test |
| `make fuzz` | Builds and runs the fuzzers |
| `make help` | Lists everything else |

The conformance commands download their test files the first time.

## License

LGPL-3.0-only. See [COPYING.LESSER](COPYING.LESSER) for the license, and
[COPYING](COPYING) for the GPL text it is written as additional permissions
on top of.

Contributions are not being accepted at this time; see
[CONTRIBUTING.md](CONTRIBUTING.md) for what is useful instead.
