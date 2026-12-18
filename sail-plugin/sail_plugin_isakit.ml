(* Sail plugin that serializes the typed AST for isakit.

   The target runs without a configuration file and supports runtime
   configuration and abstract types, so that configuration values stay
   symbolic. It applies the rewrites below and writes the result with
   [Encode]. With --isakit-dump it also writes the AST in the dump format of
   isakit-sail-ast, and with --isakit-check it compares the decoded output with
   the original AST using [Check]. With --isakit-encodings it writes the
   encoding tree of the model, which [Encodings] extracts from the AST before
   the rewrites. *)

open Libsail
open Interactive.State

let opt_check = ref false
let opt_dump = ref None
let opt_encodings = ref None
let opt_encodings_function = ref "isakit_instruction"

let options =
  [
    ( Flag.create ~prefix:["isakit"] "check",
      Arg.Set opt_check,
      "decode the output and compare it with the serialized AST"
    );
    ( Flag.create ~prefix:["isakit"] ~arg:"file" "dump",
      Arg.String (fun f -> opt_dump := Some f),
      "write the serialized AST in the dump format of isakit-sail-ast"
    );
    ( Flag.create ~prefix:["isakit"] ~arg:"file" "encodings",
      Arg.String (fun f -> opt_encodings := Some f),
      "write the encoding tree of the clauses of encdec"
    );
    ( Flag.create ~prefix:["isakit"] ~arg:"name" "encodings-function",
      Arg.Set_string opt_encodings_function,
      "the function that executes every encoding of the tree"
    );
  ]

let write_encodings ast _ _ =
  Option.iter (fun f -> Encodings.run ~function_name:!opt_encodings_function f ast) !opt_encodings

(* The rewrites of the C backend that remove mappings, string patterns,
   undefined values, negated patterns, and compound assignments. Outcomes are
   instantiated for a target that has no implementation of them, so that they
   become abstract functions. *)
let rewrites =
  let open Rewrites in
  [
    ("instantiate_outcomes", [String_arg "isakit"; Bool_arg false]);
    ("realize_mappings", []);
    ("remove_vector_subrange_pats", []);
    ("toplevel_string_append", []);
    ("pat_string_append", []);
    ("mapping_patterns", []);
    ("truncate_hex_literals", []);
    ("undefined", [Bool_arg false]);
    ("remove_not_pats", []);
    ("tuple_assignments", []);
    ("vector_concat_assignments", []);
    ("simple_struct_assignments", []);
    ("exp_lift_assign", []);
    ("merge_function_clauses", []);
    ("recheck_defs", []);
  ]

let isakit_target out_file { ast; default_sail_dir; _ } =
  let out = match out_file with Some f -> f | None -> failwith "isakit: an output file is required (-o)" in
  let oc = open_out_bin out in
  let sail_dir = Reporting.get_sail_dir default_sail_dir in
  Encode.emit_ast ~sail_dir oc ast;
  close_out oc;
  Option.iter
    (fun f ->
      let oc = open_out_bin f in
      Dump.write oc ast;
      close_out oc
    )
    !opt_dump;
  if !opt_check then Check.run ~sail_dir out ast

let () =
  Target.register ~name:"isakit" ~options ~pre_rewrites_hook:write_encodings ~rewrites ~supports_runtime_config:true ~supports_abstract_types:true
    isakit_target
  |> ignore
