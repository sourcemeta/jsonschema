#compdef jsonschema
# shellcheck shell=bash disable=SC2034,SC2154,SC1087,SC2125,SC2068

_jsonschema() {
  local context state state_descr line
  typeset -A opt_args

  local -a commands
  commands=(
    'validate:Validate instances against a schema'
    'metaschema:Validate schemas against their metaschemas'
    'compile:Compile a schema into an optimised representation'
    'test:Run unit tests against a schema'
    'fmt:Format schemas in-place or check formatting'
    'lint:Lint schemas and optionally fix issues'
    'bundle:Inline remote references in a schema'
    'inspect:Display schema locations and references'
    'encode:Encode JSON using JSON BinPack'
    'decode:Decode JSON using JSON BinPack'
    'codegen:Generate code from a JSON Schema'
    'install:Fetch and install external schema dependencies'
    'upgrade:Upgrade a schema to a newer JSON Schema dialect'
    'rdf:Turn an instance into Linked Data / JSON-LD'
    'filter:Filter a JSONL dataset using a JSON Schema'
    'llm:Ask a model for a document and validate what comes back'
    'version:Print version information'
    'help:Print help information'
  )

  local -a global_options
  global_options=(
    '(--verbose -v)'{--verbose,-v}'[Enable verbose output]'
    '(--resolve -r)'{--resolve,-r}'[Import schemas into resolution context]:schema file:_files -g "*.json *.yaml *.yml"'
    '(--default-dialect -d)'{--default-dialect,-d}'[Specify default dialect URI]:dialect URI:_jsonschema_dialects'
    '(--json -j)'{--json,-j}'[Prefer JSON output if supported]'
    '(--http -h)'{--http,-h}'[Enable HTTP resolution]'
    '(--debug -g)'{--debug,-g}'[Enable debug output]'
    '*'{--header,-H}'[Send a custom HTTP header (Name: Value)]:header:'
    '(--configuration -C)'{--configuration,-C}'[Use the given configuration file]:configuration file:_files'
    '--color[Control terminal colors]:when:(auto always never)'
  )

  _arguments -C \
    '1: :->command' \
    '*:: :->option-or-argument' \
    && return 0

  case $state in
    command)
      _describe -t commands 'jsonschema command' commands
      ;;
    option-or-argument)
      local command=$line[1]
      case $command in
        validate)
          _arguments \
            ${global_options[@]} \
            '(--benchmark -b)'{--benchmark,-b}'[Enable benchmarking mode (single file only)]' \
            '(--loop -l)'{--loop,-l}'[Number of loop iterations]:iterations:' \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--trace -t)'{--trace,-t}'[Enable trace output (single instance only)]' \
            '(--fast -f)'{--fast,-f}'[Optimise for speed]' \
            '(--template -m)'{--template,-m}'[Use pre-compiled schema template]:template file:_files -g "*.json"' \
            '(--valid -V --invalid -I)'{--valid,-V}'[Assert that every instance validates]' \
            '(--valid -V --invalid -I)'{--invalid,-I}'[Assert that every instance fails validation]' \
            '1:schema file:_files -g "*.json *.yaml *.yml"' \
            '*:instance file:_files -g "*.json *.yaml *.yml *.jsonl"'
          ;;
        metaschema)
          _arguments \
            ${global_options[@]} \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--trace -t)'{--trace,-t}'[Enable trace output (single schema only)]' \
            '(--continue -c)'{--continue,-c}'[Report every failing schema]' \
            '*:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        compile)
          _arguments \
            ${global_options[@]} \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--fast -f)'{--fast,-f}'[Optimise for speed]' \
            '(--minify -m)'{--minify,-m}'[Minify output]' \
            '1:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        test)
          _arguments \
            ${global_options[@]} \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--jobs -J)'{--jobs,-J}'[Specify the level of parallelism]:count:' \
            '*:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        fmt)
          _arguments \
            ${global_options[@]} \
            '(--check -c)'{--check,-c}'[Check formatting without modifying]' \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--keep-ordering -k)'{--keep-ordering,-k}'[Keep original key ordering]' \
            '(--indentation -n)'{--indentation,-n}'[Specify indentation spaces]:spaces:(2 4 8)' \
            '*:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        lint)
          _arguments \
            ${global_options[@]} \
            '(--fix -f)'{--fix,-f}'[Fix issues automatically]' \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--exclude -x)'{--exclude,-x}'[Exclude specific rule]:rule name:' \
            '(--only -o)'{--only,-o}'[Only run specific rule]:rule name:' \
            '(--list -l)'{--list,-l}'[List all enabled rules]' \
            '(--indentation -n)'{--indentation,-n}'[Specify indentation spaces]:spaces:(2 4 8)' \
            '(--rule -a)'{--rule,-a}'[Add a custom lint rule]:rule schema:_files -g "*.json *.yaml *.yml"' \
            '(--top-level-rule -t)'{--top-level-rule,-t}'[Add a custom lint rule that only runs against the document root]:rule schema:_files -g "*.json *.yaml *.yml"' \
            '*:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        bundle)
          _arguments \
            ${global_options[@]} \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--without-id -w)'{--without-id,-w}'[Bundle without ID]' \
            '1:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        inspect)
          _arguments \
            ${global_options[@]} \
            '1:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        encode)
          _arguments \
            ${global_options[@]} \
            '1:input file:_files -g "*.json *.jsonl"' \
            '2:output file:_files'
          ;;
        decode)
          _arguments \
            ${global_options[@]} \
            '1:input file:_files -g "*.binpack"' \
            '2:output file:_files -g "*.json *.jsonl"'
          ;;
        codegen)
          _arguments \
            ${global_options[@]} \
            '(--name -n)'{--name,-n}'[Specify type name prefix]:name:' \
            '(--target -t)'{--target,-t}'[Specify target language]:target:(typescript)' \
            '1:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        install)
          _arguments \
            ${global_options[@]} \
            '(--force -f)'{--force,-f}'[Re-fetch all dependencies]' \
            '(--frozen -z)'{--frozen,-z}'[Strictly verify against the lock file]' \
            '1:schema URI:' \
            '2:destination path:_files'
          ;;
        upgrade)
          _arguments \
            ${global_options[@]} \
            '(--to -t)'{--to,-t}'[Target dialect]:dialect:(draft4 draft6 draft7 2019-09 2020-12 openapi3.1 openapi3.2)' \
            '1:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        llm)
          _arguments \
            ${global_options[@]} \
            '(--ask -a)'{--ask,-a}'[The prompt to send]:prompt:' \
            '(--url -u)'{--url,-u}'[The completion endpoint URL]:url:' \
            '(--model -m)'{--model,-m}'[The model to ask]:model:' \
            '*'{--param,-p}'[Set a request body value (<pointer>=<value>)]:parameter:' \
            '(--upgrade -U)'{--upgrade,-U}'[Spell the schema as the given dialect]:dialect:(draft4 draft6 draft7 2019-09 2020-12)' \
            '(--timeout -T)'{--timeout,-T}'[Seconds to wait for the response]:seconds:' \
            '(--raw -R)'{--raw,-R}'[Print the response envelope without reading it]' \
            '(--dry-run -D)'{--dry-run,-D}'[Print the request instead of sending it]' \
            '(--trace -t)'{--trace,-t}'[Enable trace output]' \
            '(--without-id -w)'{--without-id,-w}'[Remove schema identifiers before sending]' \
            '1:schema file:_files -g "*.json *.yaml *.yml"'
          ;;
        rdf)
          _arguments \
            ${global_options[@]} \
            '(--flatten -l)'{--flatten,-l}'[Flatten the JSON-LD output]' \
            '(--compact -c)'{--compact,-c}'[Compact the JSON-LD output against a context]:context file:_files -g "*.json *.yaml *.yml"' \
            '(--fast -f)'{--fast,-f}'[Optimise for speed]' \
            '(--format-assertion -F)'{--format-assertion,-F}'[Compile format as an assertion]' \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '1:schema file:_files -g "*.json *.yaml *.yml"' \
            '2:instance file:_files -g "*.json *.yaml *.yml"'
          ;;
        filter)
          _arguments \
            ${global_options[@]} \
            '(--extension -e)'{--extension,-e}'[Specify file extension]:extension:_jsonschema_extensions' \
            '(--ignore -i)'{--ignore,-i}'[Ignore schemas or directories]:path:_files' \
            '(--entrypoint -p)'{--entrypoint,-p}'[Compile a subschema by JSON Pointer or URI]:entrypoint:' \
            '(--format-assertion -F)'{--format-assertion,-F}'[Compile format as an assertion]' \
            '1:schema file:_alternative "values:standard input:(-)" "files:schema:_files -g \"*.json *.yaml *.yml\""' \
            '2:dataset file:_alternative "values:standard input:(-)" "files:dataset:_files -g \"*.jsonl *.jsonl.gz\""'
          ;;
        version|help)
          _arguments \
            ${global_options[@]}
          ;;
      esac
      ;;
  esac
}

_jsonschema_extensions() {
  local -a extensions
  extensions=('.json' '.yaml' '.yml')
  _describe -t extensions 'file extension' extensions
}

_jsonschema_dialects() {
  local -a dialects
  dialects=(
    'https://json-schema.org/draft/2020-12/schema:Draft 2020-12'
    'https://json-schema.org/draft/2019-09/schema:Draft 2019-09'
    'https://json-schema.org/draft-07/schema:Draft 07'
    'https://json-schema.org/draft-06/schema:Draft 06'
    'https://json-schema.org/draft-04/schema:Draft 04'
    'https://json-schema.org/draft-03/schema:Draft 03'
  )
  _describe -t dialects 'JSON Schema dialect' dialects
}

_jsonschema "$@"
