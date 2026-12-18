(* Extraction of the encoding tree of a Sail model.

   The encodings are the clauses of the mapping encdec, read from the typed
   AST before the rewrites remove mappings, and those of encdec_compressed,
   whose 16-bit instructions lie in the low bits of a 32-bit word whose other
   bits are free. A 32-bit encoding ends with the bits 11 and a 16-bit one
   does not, so the two are disjoint. The side of a clause that is a
   bitvector concatenation gives the condition of the encoding. Literal
   segments fix bits, variables and slices leave them free, and a segment
   that applies a mapping whose clauses pair constants with bit literals
   expands the clause once per entry, binding the argument of the mapping to
   the constant of the entry. Any other mapping leaves its bits free. The
   clause that matches every word is the fallback for illegal instructions
   and is left out.

   With a value of xlen, a clause whose guard compares xlen with constants in
   a way that makes it false is left out as well.

   The encodings are ranked, and each one owns the words of its pattern that
   no encoding of higher rank matches, so that every word of a pattern
   belongs to exactly one encoding. The decoder tries the clauses in order,
   so an encoding ranks below every earlier encoding without a guard that it
   overlaps. It also ranks below a guarded earlier one whose pattern fixes at
   least as many bits, and above the other guarded earlier ones, as a hint
   ranks above the instruction it refines. Every encoding executes the
   function of its mapping, which decodes the word in full, so the encoding
   that owns a word names it without changing its semantics.

   An encoding is named after the mnemonic that the clause of the mapping
   assembly gives its constructor with the bound arguments. Encodings with
   the same mnemonic append the constants they bind differently. An encoding
   lies in a group named after the directory of its extension and a class
   named after its constructor in lower case, and its features are the guard
   of its clause as a typed Sail expression. The output is the JSON format of
   the encoding tree of isakit. *)

open Libsail
open Ast
open Ast_util

exception Unsupported of Parse_ast.l * string

let unsupported l message = raise (Unsupported (l, message))

let collect_mappings defs =
  let table = Hashtbl.create 64 in
  let add id cls =
    let name = string_of_id id in
    let previous = Option.value ~default:[] (Hashtbl.find_opt table name) in
    Hashtbl.replace table name (previous @ cls)
  in
  List.iter
    (fun (DEF_aux (d, _)) ->
      match d with
      | DEF_mapdef (MD_aux (MD_mapping (id, _, cls), _)) -> add id cls
      | DEF_scattered (SD_aux (SD_mapcl (id, cl), _)) -> add id [cl]
      | _ -> ()
    )
    defs;
  table

let rec strip (MP_aux (p, _) as mp) = match p with MP_typ (p, _) | MP_as (p, _) -> strip p | _ -> mp

(* The bits of a bitvector literal, most significant first. *)
let bits_of_lit (L_aux (lit, _)) =
  let hex c =
    let v = int_of_string ("0x" ^ String.make 1 c) in
    String.init 4 (fun i -> if v land (8 lsr i) <> 0 then '1' else '0')
  in
  let text () =
    String.concat "" (String.split_on_char '_' (string_of_lit (L_aux (lit, Parse_ast.Unknown))))
  in
  match lit with
  | L_bin _ ->
      let s = text () in
      Some (String.sub s 2 (String.length s - 2))
  | L_hex _ ->
      let s = text () in
      let digits = String.sub s 2 (String.length s - 2) in
      Some (String.concat "" (List.map hex (List.of_seq (String.to_seq digits))))
  | _ -> None

let width_of (MP_aux (_, (l, _)) as mp) =
  let env = Type_check.env_of_mpat mp in
  match Type_check.destruct_bitvector env (Type_check.typ_of_mpat mp) with
  | Some n -> (
      match nexp_simp n with
      | Nexp_aux (Nexp_constant c, _) -> Big_int.to_int c
      | _ -> unsupported l "a segment whose width is not a constant"
    )
  | None -> unsupported l "a segment that is not a bitvector"

let all_some xs = if List.for_all Option.is_some xs then Some (List.map Option.get xs) else None

(* The text of a constant pattern, which is an enumeration member, a
   constructor without arguments, a literal, or a tuple or a structure of
   constants. Structure fields are sorted, so that equal constants have equal
   text. *)
let rec constant_of mp =
  match strip mp with
  | MP_aux (MP_lit lit, _) -> Some (string_of_lit lit)
  | MP_aux (MP_id id, _) when Type_check.is_enum_member id (Type_check.env_of_mpat mp) -> Some (string_of_id id)
  | MP_aux (MP_app (id, ([] | [MP_aux (MP_lit (L_aux (L_unit, _)), _)])), _) -> Some (string_of_id id)
  | MP_aux (MP_tuple ps, _) ->
      Option.map (fun cs -> "(" ^ String.concat ", " cs ^ ")") (all_some (List.map constant_of ps))
  | MP_aux (MP_struct (_, fps), _) ->
      let fields =
        all_some (List.map (fun (id, p) -> Option.map (fun c -> string_of_id id ^ " = " ^ c) (constant_of p)) fps)
      in
      Option.map (fun fs -> "struct { " ^ String.concat ", " (List.sort compare fs) ^ " }") fields
  | _ -> None

let pattern_of_mpexp (MPat_aux (p, _)) = match p with MPat_pat p -> (p, None) | MPat_when (p, g) -> (p, Some g)

(* The entries of a mapping that pairs constants with bit literals, or None
   when the mapping has another clause. *)
let table mappings name =
  match Hashtbl.find_opt mappings name with
  | None -> None
  | Some cls ->
      let entry (MCL_aux (cl, _)) =
        match cl with
        | MCL_bidir (a, b) -> (
            let a, ga = pattern_of_mpexp a and b, gb = pattern_of_mpexp b in
            if ga <> None || gb <> None then None
            else (
              let bits p = match strip p with MP_aux (MP_lit lit, _) -> bits_of_lit lit | _ -> None in
              match (bits b, constant_of a, bits a, constant_of b) with
              | Some bs, Some c, _, _ -> Some (c, bs)
              | _, _, Some bs, Some c -> Some (c, bs)
              | _ -> None
            )
          )
        | _ -> None
      in
      let entries = List.map entry cls in
      if List.for_all Option.is_some entries then Some (List.map Option.get entries) else None

(* The alternatives of a bitvector pattern, each the bits it fixes and the
   constants it binds variables to. *)
let rec alternatives mappings mp : (string * (string * string) list) list =
  let (MP_aux (p, (l, _))) = strip mp in
  match p with
  | MP_lit lit -> (
      match bits_of_lit lit with Some bs -> [(bs, [])] | None -> unsupported l "a literal that is not a bitvector"
    )
  | MP_id _ -> [(String.make (width_of mp) 'x', [])]
  | MP_vector_subrange (_, a, b) -> [(String.make (abs (Big_int.to_int a - Big_int.to_int b) + 1) 'x', [])]
  | MP_vector_concat ps | MP_vector ps ->
      List.fold_left
        (fun acc p ->
          let next = alternatives mappings p in
          List.concat_map
            (fun (bits, binds) ->
              List.filter_map
                (fun (bits', binds') ->
                  let conflict =
                    List.exists
                      (fun (v, c) -> match List.assoc_opt v binds with Some c' -> c <> c' | None -> false)
                      binds'
                  in
                  if conflict then None else Some (bits ^ bits', binds @ binds')
                )
                next
            )
            acc
        )
        [("", [])] ps
  | MP_app (m, [arg]) when Hashtbl.mem mappings (string_of_id m) -> (
      let width = width_of mp in
      match table mappings (string_of_id m) with
      | None -> [(String.make width 'x', [])]
      | Some entries -> (
          List.iter
            (fun (_, bs) ->
              if String.length bs <> width then unsupported l ("an entry of " ^ string_of_id m ^ " of another width")
            )
            entries;
          match (strip arg, constant_of arg) with
          | MP_aux (MP_id v, _), None -> List.map (fun (c, bs) -> (bs, [(string_of_id v, c)])) entries
          | _, Some c -> List.filter_map (fun (c', bs) -> if c = c' then Some (bs, []) else None) entries
          | _ -> unsupported l ("an argument of " ^ string_of_id m ^ " that is not a variable or a constant")
        )
    )
  | _ -> unsupported l "a bitvector pattern of this form"

(* The arguments of the constructor of a clause, each a constant or the name
   of a variable, after the bindings of an alternative. *)
type arg = Const of string | Var of string

let constructor_of mp binds =
  let arg p =
    match constant_of p with
    | Some c -> Const c
    | None -> (
        match strip p with
        | MP_aux (MP_id v, _) -> (
            match List.assoc_opt (string_of_id v) binds with Some c -> Const c | None -> Var (string_of_id v)
          )
        | _ -> Var "_"
      )
  in
  match strip mp with
  | MP_aux (MP_app (id, [MP_aux (MP_tuple ps, _)]), _) | MP_aux (MP_app (id, ps), _) ->
      (string_of_id id, List.map arg ps)
  | MP_aux (MP_id id, _) -> (string_of_id id, [])
  | MP_aux (_, (l, _)) -> unsupported l "a clause whose instruction side is not a constructor"

(* The entries of a mapping that pairs constants with string literals. *)
let table_strings mappings name =
  match Hashtbl.find_opt mappings name with
  | None -> None
  | Some cls ->
      let entry (MCL_aux (cl, _)) =
        match cl with
        | MCL_bidir (a, b) -> (
            let a, _ = pattern_of_mpexp a and b, _ = pattern_of_mpexp b in
            match (constant_of a, strip b) with
            | Some c, MP_aux (MP_lit (L_aux (L_string s, _)), _) -> Some (c, s)
            | _ -> None
          )
        | _ -> None
      in
      Some (List.filter_map entry cls)

(* The assembly syntax that the mapping assembly gives a constructor with its
   arguments, where a variable field is written <name> and a part that cannot
   be rendered is written ?. *)
let assembly_of mappings (ctor, args) =
  let clauses = Option.value ~default:[] (Hashtbl.find_opt mappings "assembly") in
  let try_clause (MCL_aux (cl, _)) =
    match cl with
    | MCL_bidir (a, b) -> (
        let a, _ = pattern_of_mpexp a and b, _ = pattern_of_mpexp b in
        let ctor', params = constructor_of a [] in
        if ctor' <> ctor || List.length params <> List.length args then None
        else (
          let env = ref [] in
          let unify param arg =
            match (param, arg) with
            | Var "_", _ -> true
            | Var v, a ->
                env := (v, a) :: !env;
                true
            | Const c, Const c' -> c = c'
            | Const _, Var _ -> false
          in
          if not (List.for_all2 unify params args) then None
          else (
            let value v = List.assoc_opt v !env in
            let lookup m c =
              match table_strings mappings m with Some entries -> List.assoc_opt c entries | None -> None
            in
            let rec text mp =
              match strip mp with
              | MP_aux (MP_lit (L_aux (L_string s, _)), _) -> Some s
              | MP_aux (MP_string_append ps, _) ->
                  Some (String.concat "" (List.map (fun p -> Option.value ~default:"?" (text p)) ps))
              | MP_aux (MP_app (f, ([] | [MP_aux (MP_lit (L_aux (L_unit, _)), _)])), _) -> (
                  match string_of_id f with "spc" -> Some " " | "sep" -> Some ", " | "opt_spc" -> Some "" | _ -> None
                )
              | MP_aux (MP_app (f, xs), _) -> (
                  let xs = match xs with [MP_aux (MP_tuple ys, _)] -> ys | _ -> xs in
                  let arg x =
                    match strip x with
                    | MP_aux (MP_id v, _) -> (
                        match value (string_of_id v) with
                        | Some a -> Some a
                        | None -> Some (Var (string_of_id v))
                      )
                    | _ -> None
                  in
                  let args = List.map arg xs in
                  let constants = List.filter_map (function Some (Const c) -> Some c | _ -> None) args in
                  if List.length constants = List.length xs then
                    lookup (string_of_id f)
                      (match constants with [c] -> c | cs -> "(" ^ String.concat ", " cs ^ ")")
                  else (
                    let names = List.filter_map (function Some (Var name) -> Some name | _ -> None) args in
                    Some ("<" ^ String.concat "," names ^ ">")
                  )
                )
              | MP_aux (MP_id v, _) -> (
                  match value (string_of_id v) with Some (Var name) -> Some ("<" ^ name ^ ">") | _ -> None
                )
              | _ -> None
            in
            text b
          )
        )
      )
    | _ -> None
  in
  List.find_map try_clause clauses

(* Conditions over words, as in the encoding tree. *)
let merge a b =
  let n = String.length a in
  let out = Bytes.make n 'x' in
  let ok = ref true in
  for i = 0 to n - 1 do
    match (a.[i], b.[i]) with
    | 'x', c | c, 'x' -> Bytes.set out i c
    | c, c' when c = c' -> Bytes.set out i c
    | _ -> ok := false
  done;
  if !ok then Some (Bytes.to_string out) else None

let contains outer inner =
  let ok = ref true in
  String.iteri (fun i c -> if c <> 'x' && inner.[i] <> c then ok := false) outer;
  !ok

(* Returns whether the exclusions together cover every word of a pattern. *)
let rec covered pattern excludes =
  match List.find_opt (fun e -> merge pattern e <> None) excludes with
  | None -> false
  | Some e when contains e pattern -> true
  | Some e ->
      (* Split on the first bit the exclusion fixes and the pattern leaves
         free. *)
      let i = ref (-1) in
      String.iteri (fun j c -> if !i < 0 && c <> 'x' && pattern.[j] = 'x' then i := j) e;
      let with_bit c = String.mapi (fun j p -> if j = !i then c else p) pattern in
      covered (with_bit '0') excludes && covered (with_bit '1') excludes

type encoding = {
  name : string;
  base : string;
  function_name : string;
  group : string;
  ctor : string;
  pattern : string;
  mutable exclude : string list;
  guard : string option;
  binds : (string * string) list;
  title : string;
  assembly : string;
}

(* The number of bits a pattern fixes. *)
let fixed pattern = String.fold_left (fun n c -> if c = 'x' then n else n + 1) 0 pattern

let add_exclusion e overlap =
  if not (List.exists (fun x -> contains x overlap) e.exclude) then
    e.exclude <- overlap :: List.filter (fun x -> not (contains overlap x)) e.exclude

let group_of l =
  match Reporting.simp_loc l with
  | None -> "unknown"
  | Some (p, _) ->
      let path = Sail_file.Path.to_string (Sail_file.to_path p.pos_fname) in
      let path = if Filename.is_relative path then Filename.concat (Sys.getcwd ()) path else path in
      let parts = String.split_on_char '/' path in
      let rec find = function
        | "extensions" :: ext :: _ -> Some ext
        | _ :: rest -> find rest
        | [] -> None
      in
      let dir = match List.rev parts with _ :: d :: _ -> d | _ -> "unknown" in
      Option.value ~default:dir (find parts)

(* An identifier made of the letters and digits of a text in upper case, with
   every other run of characters replaced by one underscore. *)
let identifier text =
  let b = Buffer.create (String.length text) in
  String.iter
    (fun c ->
      match c with
      | 'a' .. 'z' | 'A' .. 'Z' | '0' .. '9' -> Buffer.add_char b (Char.uppercase_ascii c)
      | _ ->
          let n = Buffer.length b in
          if n > 0 && Buffer.nth b (n - 1) <> '_' then Buffer.add_char b '_'
    )
    text;
  let s = Buffer.contents b in
  if String.ends_with ~suffix:"_" s then String.sub s 0 (String.length s - 1) else s

(* A mapping that decodes instructions of a width, whose encodings the
   function of the decoder executes. A narrower instruction lies in the low
   bits of a 32-bit word, whose other bits are free. *)
type decoder = { mapping : string; width : int; decoder_function : string }

(* The value of a guard when xlen has a value, where the comparisons of xlen
   with constants decide it, or None when they do not. *)
let rec guard_value xlen (E_aux (e, _)) =
  let rec int_value (E_aux (e, _)) =
    match e with
    | E_id id when string_of_id id = "xlen" -> Some (Big_int.of_int xlen)
    | E_sizeof (Nexp_aux (Nexp_id id, _)) when string_of_id id = "xlen" -> Some (Big_int.of_int xlen)
    | E_lit (L_aux (L_num n, _)) -> Some n
    | E_typ (_, e) -> int_value e
    | _ -> None
  in
  match e with
  | E_lit (L_aux (L_true, _)) -> Some true
  | E_lit (L_aux (L_false, _)) -> Some false
  | E_typ (_, e) -> guard_value xlen e
  | E_app (f, args) -> (
      match (string_of_id f, args) with
      | "and_bool", [a; b] -> (
          match (guard_value xlen a, guard_value xlen b) with
          | Some false, _ | _, Some false -> Some false
          | Some true, Some true -> Some true
          | _ -> None
        )
      | "or_bool", [a; b] -> (
          match (guard_value xlen a, guard_value xlen b) with
          | Some true, _ | _, Some true -> Some true
          | Some false, Some false -> Some false
          | _ -> None
        )
      | ("not_bool" | "not"), [a] -> Option.map not (guard_value xlen a)
      | "eq_int", [a; b] -> (
          match (int_value a, int_value b) with Some x, Some y -> Some (Big_int.equal x y) | _ -> None
        )
      | "neq_int", [a; b] -> (
          match (int_value a, int_value b) with Some x, Some y -> Some (not (Big_int.equal x y)) | _ -> None
        )
      | _ -> None
    )
  | _ -> None

let extract ?xlen mappings decoders =
  let encodings = ref [] in
  let clauses_of d =
    match Hashtbl.find_opt mappings d.mapping with
    | Some clauses -> List.map (fun c -> (d, c)) clauses
    | None -> []
  in
  List.iter
    (fun (d, MCL_aux (cl, (da, _))) ->
      let l = da.loc in
      match cl with
      | MCL_bidir (a, b) ->
          let ast, ga = pattern_of_mpexp a and word, gb = pattern_of_mpexp b in
          let guard_exp = match (ga, gb) with Some g, _ | None, Some g -> Some g | _ -> None in
          let guard = Option.map string_of_exp guard_exp in
          (* A clause whose guard the value of xlen makes false never decodes. *)
          let impossible =
            match (xlen, guard_exp) with Some n, Some g -> guard_value n g = Some false | _ -> false
          in
          let fallback =
            impossible || match strip word with MP_aux (MP_id _, _) -> width_of word = d.width | _ -> false
          in
          let word_loc = match word with MP_aux (_, (wl, _)) when Reporting.simp_loc wl <> None -> wl | _ -> l in
          if not fallback then
            List.iter
              (fun (bits, binds) ->
                if String.length bits <> d.width then
                  unsupported l (Printf.sprintf "an encoding that is not %d bits wide: %s" d.width bits);
                let bits = String.make (32 - d.width) 'x' ^ bits in
                let ctor, args = constructor_of ast binds in
                let assembly = Option.value ~default:"" (assembly_of mappings (ctor, args)) in
                let mnemonic =
                  match String.index_opt assembly ' ' with Some i -> String.sub assembly 0 i | None -> assembly
                in
                let title =
                  if mnemonic = "" || String.contains mnemonic '<' || String.contains mnemonic '?' then ctor
                  else mnemonic
                in
                let e =
                  {
                    name = identifier title;
                    base = identifier title;
                    function_name = d.decoder_function;
                    group = group_of word_loc;
                    ctor;
                    pattern = bits;
                    exclude = [];
                    guard;
                    binds;
                    title;
                    assembly;
                  }
                in
                encodings := e :: !encodings
              )
              (alternatives mappings word)
      | _ -> unsupported l ("a clause of " ^ d.mapping ^ " that is not bidirectional")
    )
    (List.concat_map clauses_of decoders);
  (* The encodings in order of priority, highest first. Each one comes right
     after the last earlier encoding that keeps the words they share, and
     before every other encoding it overlaps. *)
  let priority =
    List.fold_left
      (fun order e ->
        let keeps x = merge x.pattern e.pattern <> None && (x.guard = None || fixed x.pattern >= fixed e.pattern) in
        let last = ref (-1) in
        List.iteri (fun i x -> if keeps x then last := i) order;
        List.filteri (fun i _ -> i <= !last) order @ (e :: List.filteri (fun i _ -> i > !last) order)
      )
      [] (List.rev !encodings)
  in
  (* An encoding owns the words of its pattern that no encoding of higher
     priority matches. *)
  ignore
    (List.fold_left
       (fun higher e ->
         List.iter (fun h -> Option.iter (add_exclusion e) (merge h.pattern e.pattern)) higher;
         higher @ [e]
       )
       [] priority
    );
  let live, dead = List.partition (fun e -> not (covered e.pattern e.exclude)) (List.rev !encodings) in
  encodings := List.rev live;
  List.iter (fun e -> e.exclude <- List.rev e.exclude) !encodings;
  (* Encodings that share a name are told apart by the constants their clause
     binds differently. *)
  let names = Hashtbl.create 64 in
  List.iter
    (fun e -> Hashtbl.replace names e.name (e :: Option.value ~default:[] (Hashtbl.find_opt names e.name)))
    !encodings;
  let renamed =
    List.map
      (fun e ->
        let same = Hashtbl.find names e.name in
        if List.length same < 2 then e
        else (
          let differs (v, c) = List.exists (fun o -> List.assoc_opt v o.binds <> Some c) same in
          let suffix = List.filter_map (fun (v, c) -> if differs (v, c) then Some c else None) e.binds in
          { e with name = identifier (String.concat "_" (e.name :: suffix)) }
        )
      )
      !encodings
  in
  encodings := renamed;
  (List.rev !encodings, List.map (fun e -> e.name) dead)

(* The name of the class of a constructor, which is in lower case so that it
   differs from the names of encodings. *)
let class_name ctor = String.lowercase_ascii ctor

(* JSON output. *)
let json_string s =
  let b = Buffer.create (String.length s + 2) in
  Buffer.add_char b '"';
  String.iter
    (fun c ->
      match c with
      | '"' -> Buffer.add_string b "\\\""
      | '\\' -> Buffer.add_string b "\\\\"
      | '\n' -> Buffer.add_string b "\\n"
      | c when Char.code c < 0x20 -> Buffer.add_string b (Printf.sprintf "\\u%04x" (Char.code c))
      | c -> Buffer.add_char b c
    )
    s;
  Buffer.add_char b '"';
  Buffer.contents b

(* The pattern of the bits on which all patterns agree. *)
let common = function
  | [] -> String.make 32 'x'
  | p :: ps -> List.fold_left (fun acc q -> String.mapi (fun i c -> if c = q.[i] then c else 'x') acc) p ps

let condition pattern exclude =
  Printf.sprintf "{\"pattern\": %s, \"exclude\": [%s]}" (json_string pattern)
    (String.concat ", " (List.map json_string exclude))

(* The distinct keys of a list in the order of their first occurrence. *)
let ordered key xs =
  List.fold_left (fun acc x -> if List.mem (key x) acc then acc else acc @ [key x]) [] xs

let write oc encodings =
  let p fmt = Printf.fprintf oc fmt in
  let encoding indent e =
    p "%s{\"name\": %s, \"function\": %s, \"condition\": %s, \"title\": %s" indent (json_string e.name)
      (json_string e.function_name) (condition e.pattern e.exclude) (json_string e.title);
    if e.assembly <> "" then p ", \"assembly\": %s" (json_string e.assembly);
    Option.iter (fun g -> p ", \"features\": %s" (json_string g)) e.guard;
    p "}"
  in
  let groups = ordered (fun e -> e.group) encodings in
  p "{\n  \"format\": 1,\n  \"isa\": \"RISC-V\",\n  \"root\": {\n    \"name\": \"root\",\n";
  p "    \"condition\": %s,\n    \"children\": [\n" (condition (String.make 32 'x') []);
  List.iteri
    (fun gi g ->
      let members = List.filter (fun e -> e.group = g) encodings in
      p "      {\n        \"name\": %s,\n        \"condition\": %s,\n        \"children\": [\n" (json_string g)
        (condition (common (List.map (fun e -> e.pattern) members)) []);
      let ctors = ordered (fun e -> e.ctor) members in
      List.iteri
        (fun ci c ->
          let cls = List.filter (fun e -> e.ctor = c) members in
          p "          {\n            \"iclass\": %s,\n            \"condition\": %s,\n            \"encodings\": [\n"
            (json_string (class_name c))
            (condition (common (List.map (fun e -> e.pattern) cls)) []);
          List.iteri
            (fun ei e ->
              encoding "              " e;
              p "%s\n" (if ei + 1 < List.length cls then "," else "")
            )
            cls;
          p "            ]\n          }%s\n" (if ci + 1 < List.length ctors then "," else "")
        )
        ctors;
      p "        ]\n      }%s\n" (if gi + 1 < List.length groups then "," else "")
    )
    groups;
  p "    ]\n  }\n}\n"

let has_function defs name =
  List.exists
    (fun (DEF_aux (d, _)) ->
      match d with DEF_fundef fd -> string_of_id (id_of_fundef fd) = name | _ -> false
    )
    defs

let tree_error message = raise (Reporting.err_general Parse_ast.Unknown ("isakit: encoding tree: " ^ message))

(* The first bit that a pattern fixes and another leaves free. *)
let split_bit fixing free =
  let rec go i =
    if i >= String.length fixing then None else if fixing.[i] <> 'x' && free.[i] = 'x' then Some i else go (i + 1)
  in
  go 0

(* Checks that every word that an exclusion removes from the pattern of an
   encoding belongs to another encoding. *)
let check_coverage encodings =
  let owns e r = contains e.pattern r && not (List.exists (fun x -> merge r x <> None) e.exclude) in
  let rec owned r =
    let hits =
      List.filter
        (fun e -> match merge e.pattern r with Some m -> not (covered m e.exclude) | None -> false)
        encodings
    in
    hits <> []
    && (List.exists (fun e -> owns e r) hits
       ||
       let candidates = List.concat_map (fun e -> e.pattern :: List.filter (fun x -> merge r x <> None) e.exclude) hits in
       match List.find_map (fun q -> split_bit q r) candidates with
       | None -> false
       | Some i ->
           let with_bit c = String.mapi (fun j b -> if j = i then c else b) r in
           owned (with_bit '0') && owned (with_bit '1')
       )
  in
  List.iter
    (fun e ->
      List.iter
        (fun x ->
          match merge e.pattern x with
          | Some r when not (owned r) ->
              tree_error ("some words of " ^ r ^ ", which " ^ e.name ^ " excludes, belong to no encoding")
          | _ -> ()
        )
        e.exclude
    )
    encodings

(* Checks that a name selects what it says: no encoding has the name of a
   group or a class, no class has the name of a group, and encodings share a
   name only when the reader numbers them, which needs the names before
   numbering to be free. *)
let check_names encodings =
  let groups = List.map (fun e -> e.group) encodings in
  let classes = List.map (fun e -> class_name e.ctor) encodings in
  List.iter
    (fun c -> if List.mem c groups then tree_error ("the class " ^ c ^ " has the name of a group"))
    classes;
  List.iter
    (fun e ->
      if List.mem e.name groups || List.mem e.name classes then
        tree_error ("the encoding " ^ e.name ^ " has the name of a group or a class");
      let same = List.filter (fun o -> o.name = e.name) encodings in
      if List.length same > 1 then begin
        if List.exists (fun o -> o.name <> o.base) same then
          tree_error ("several encodings are named " ^ e.name ^ " after telling apart encodings of one mnemonic");
        let numbered o =
          let prefix = e.name ^ "_" in
          String.starts_with ~prefix o.name
          && String.length o.name > String.length prefix
          && String.for_all
               (fun c -> c >= '0' && c <= '9')
               (String.sub o.name (String.length prefix) (String.length o.name - String.length prefix))
        in
        Option.iter
          (fun o -> tree_error ("the encoding " ^ o.name ^ " has the name the reader gives a repeated " ^ e.name))
          (List.find_opt numbered encodings)
      end
    )
    encodings

(* Checks that no word satisfies the conditions of two encodings. *)
let check_disjoint encodings =
  let rec pairs = function
    | [] -> ()
    | e :: rest ->
        List.iter
          (fun o ->
            match merge e.pattern o.pattern with
            | Some overlap when not (covered overlap (e.exclude @ o.exclude)) ->
                tree_error ("the encodings " ^ e.name ^ " and " ^ o.name ^ " overlap in " ^ overlap)
            | _ -> ()
          )
          rest;
        pairs rest
  in
  pairs encodings

(* The encodings are those of encdec, which the function executes, and those
   of encdec_compressed when the model has it, which the compressed function
   executes. *)
let run ?xlen ~function_name ~compressed_function file (ast : Type_check.typed_ast) =
  let mappings = collect_mappings ast.defs in
  if not (Hashtbl.mem mappings "encdec") then tree_error "a model without the mapping encdec";
  let decoders =
    { mapping = "encdec"; width = 32; decoder_function = function_name }
    ::
    (if Hashtbl.mem mappings "encdec_compressed" then
       [{ mapping = "encdec_compressed"; width = 16; decoder_function = compressed_function }]
     else []
    )
  in
  List.iter
    (fun d ->
      if not (has_function ast.defs d.decoder_function) then
        raise (Reporting.err_general Parse_ast.Unknown ("isakit: the model has no function " ^ d.decoder_function))
    )
    decoders;
  let encodings, dead =
    try extract ?xlen mappings decoders
    with Unsupported (l, message) -> raise (Reporting.err_general l ("isakit: encoding tree: " ^ message))
  in
  check_disjoint encodings;
  check_coverage encodings;
  check_names encodings;
  List.iter (fun n -> Printf.eprintf "isakit: warning: the encoding %s is covered by other clauses\n" n) dead;
  let oc = open_out_bin file in
  write oc encodings;
  close_out oc
