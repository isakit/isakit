(** Serializes the typed AST of an Intel ISA specification to MessagePack.

    The program loads and type-checks its files as iii does, then writes the
    declarations that iii would execute, including those of the standard
    library.

    The output is a stream of self-contained MessagePack values. The first
    value is the header [["iii-ast", version]]. Every following value is an
    entry [[kind, payload]]:
    - kind 0 defines the next file index with a file name,
    - kind 1 defines the next identifier index with [[name, tag]], where the
      tag is nil for an identifier without a tag,
    - kind 2 is a top-level declaration.

    File and identifier indices count from zero in order of definition, and
    each is defined before its first use. Identifiers are written as their
    indices. Identifiers with a tag name functions and print as [name.tag].

    Variants are encoded as an integer tag for constant constructors and as a
    list of the integer tag followed by the arguments otherwise. The tag of a
    constructor is its position in the declaration of its type in isa_ast.ml,
    loc.ml, or value.ml, counting from zero. A constructor whose only
    argument is a tuple or a record, such as [VBits of bitvector] or
    [Expr_ArrayInit of (ty * expr list)], has the components of that argument
    as its arguments, in the order of the tuple or of the declaration of the
    record in primops.ml. Every other record or tuple, such as the
    function_type of a function declaration, is a list of its fields in
    order. Options are nil or their value, and lists are lists. A source
    position is [[file, line, column, offset]], where the column and the
    offset count bytes from the start of the line and of the file. Integers
    of arbitrary size are decimal strings. Values without a literal form,
    such as records and arrays, do not occur in the AST, and the program
    fails on them. The root that iii records for an identifier derived from
    another is not written. The version changes with the layout, which
    follows the AST of isa-tools.

    The file of a position is defined once for each distinct file name in
    the AST, so two file entries may hold the same name. The name of a file
    that the program loads is the name that finds it on ISA_PATH, so the
    output does not depend on the directories of ISA_PATH. Other names, which
    line directives in the source give, are written as they are.

    The standard library is the first stdlib.isa on ISA_PATH. Unlike iii,
    the program does not search the standard library of an installation
    first. *)

open LibISA
open Isa_ast

let version = 1
let int i = Msgpck.Int i
let str s = Msgpck.String s
let list l = Msgpck.List l
let bool b = Msgpck.Bool b
let nil = Msgpck.Nil
let tagged t fields = list (int t :: fields)
let option f = function None -> nil | Some x -> f x
let plist f xs = list (List.map f xs)
let pair fa fb (a, b) = list [ fa a; fb b ]
let bigint z = str (Z.to_string z)

exception Serialize_error of string

(* Definitions discovered while encoding a declaration, in reverse order. *)
let pending : Msgpck.t list ref = ref []
let idents : (int, int) Hashtbl.t = Hashtbl.create 16384

(* The indices of the file names of positions, the file names in order of
   their indices, and the map from a file name to the name written for it. *)
let files : (string, int) Hashtbl.t = Hashtbl.create 64
let file_names : string Dynarray.t = Dynarray.create ()
let name_of_file : (string -> string) ref = ref Fun.id

let file_index file =
  match Hashtbl.find_opt files file with
  | Some i -> i
  | None ->
      let i = Hashtbl.length files in
      Hashtbl.add files file i;
      Dynarray.add_last file_names file;
      pending := list [ int 0; str (!name_of_file file) ] :: !pending;
      i

(* The tag of an identifier, which Ident prints after the name and a dot. *)
let tag (x : Ident.t) =
  if Ident.is_function x then
    let name = Ident.name x and s = Ident.to_string x in
    let n = String.length name + 1 in
    Some (int_of_string (String.sub s n (String.length s - n)))
  else None

let of_ident (x : Ident.t) =
  match Hashtbl.find_opt idents (Ident.hash x) with
  | Some i -> int i
  | None ->
      let i = Hashtbl.length idents in
      Hashtbl.add idents (Ident.hash x) i;
      let entry = list [ str (Ident.name x); option int (tag x) ] in
      pending := list [ int 1; entry ] :: !pending;
      int i

let of_pos (p : Lexing.position) =
  list
    [
      int (file_index p.pos_fname);
      int p.pos_lnum;
      int (p.pos_cnum - p.pos_bol);
      int p.pos_cnum;
    ]

let rec of_loc : Loc.t -> Msgpck.t = function
  | Unknown -> int 0
  | Int (s, l) -> tagged 1 [ str s; option of_loc l ]
  | Generated l -> tagged 2 [ of_loc l ]
  | Range (p1, p2) -> tagged 3 [ of_pos p1; of_pos p2 ]

let rec of_value : Value.value -> Msgpck.t = function
  | VBool b -> tagged 0 [ bool b ]
  | VEnum (e, i) -> tagged 1 [ of_ident e; int i ]
  | VInt i -> tagged 2 [ bigint i ]
  | VBits b -> tagged 3 [ int b.n; bigint b.v ]
  | VIntN i -> tagged 4 [ int i.n; bigint i.v ]
  | VMask m -> tagged 5 [ int m.n; bigint m.v; bigint m.m ]
  | VSlice (lo, wd) -> tagged 6 [ bigint lo; bigint wd ]
  | VString s -> tagged 7 [ str s ]
  | VTuple vs -> tagged 8 [ plist of_value vs ]
  | v ->
      raise
        (Serialize_error
           ("value without a literal form: " ^ Value.string_of_value v))

let of_binop (op : binop) =
  int
    (match op with
    | Binop_Eq -> 0
    | Binop_NtEq -> 1
    | Binop_Gt -> 2
    | Binop_GtEq -> 3
    | Binop_Lt -> 4
    | Binop_LtEq -> 5
    | Binop_Plus -> 6
    | Binop_Minus -> 7
    | Binop_Multiply -> 8
    | Binop_Divide -> 9
    | Binop_Remainder -> 10
    | Binop_Power -> 11
    | Binop_ShiftL -> 12
    | Binop_ShiftR -> 13
    | Binop_AndThen -> 14
    | Binop_OrElse -> 15
    | Binop_Or -> 16
    | Binop_Xor -> 17
    | Binop_And -> 18
    | Binop_Append -> 19
    | Binop_DUMMY -> 20
    | Binop_Quot -> 21
    | Binop_Rem -> 22
    | Binop_Div_exact -> 23
    | Binop_Divrm -> 24
    | Binop_Mod -> 25
    | Binop_BoolImplies -> 26)

let of_unop = function Unop_Negate -> int 0 | Unop_Not -> int 1

let of_can_throw = function
  | NoThrow -> int 0
  | MayThrow -> int 1
  | AlwaysThrow -> int 2

let rec of_pattern = function
  | Pat_Lit v -> tagged 0 [ of_value v ]
  | Pat_Const c -> tagged 1 [ of_ident c ]
  | Pat_Wildcard -> int 2
  | Pat_Tuple ps -> tagged 3 [ plist of_pattern ps ]
  | Pat_Set ps -> tagged 4 [ plist of_pattern ps ]
  | Pat_Range (lo, hi) -> tagged 5 [ of_expr lo; of_expr hi ]
  | Pat_Single e -> tagged 6 [ of_expr e ]

and of_expr = function
  | Expr_If (els, e) -> tagged 0 [ plist (pair of_expr of_expr) els; of_expr e ]
  | Expr_Let (v, t, e1, e2) ->
      tagged 1 [ of_ident v; of_ty t; of_expr e1; of_expr e2 ]
  | Expr_Assert (e1, e2, l) -> tagged 2 [ of_expr e1; of_expr e2; of_loc l ]
  | Expr_Binop (a, op, b) -> tagged 3 [ of_expr a; of_binop op; of_expr b ]
  | Expr_Unop (op, e) -> tagged 4 [ of_unop op; of_expr e ]
  | Expr_Field (e, f) -> tagged 5 [ of_expr e; of_ident f ]
  | Expr_Fields (e, fs) -> tagged 6 [ of_expr e; plist of_ident fs ]
  | Expr_Slices (t, e, ss) -> tagged 7 [ of_ty t; of_expr e; plist of_slice ss ]
  | Expr_WithChanges (t, e, cs) ->
      tagged 8 [ of_ty t; of_expr e; plist (pair of_change of_expr) cs ]
  | Expr_Record (tc, tes, fas) ->
      tagged 9
        [
          of_ident tc;
          plist (pair (option of_ident) of_expr) tes;
          plist (pair of_ident of_expr) fas;
        ]
  | Expr_ArrayInit (t, es) -> tagged 10 [ of_ty t; plist of_expr es ]
  | Expr_In (e, p) -> tagged 11 [ of_expr e; of_pattern p ]
  | Expr_Var v -> tagged 12 [ of_ident v ]
  | Expr_Tuple es -> tagged 13 [ plist of_expr es ]
  | Expr_Unknown t -> tagged 14 [ of_ty t ]
  | Expr_AsType (e, t) -> tagged 15 [ of_expr e; of_ty t ]
  | Expr_UApply (f, b, args, ct) ->
      tagged 16
        [
          of_expr f;
          bool b;
          plist (pair (option of_ident) of_expr) args;
          of_can_throw ct;
        ]
  | Expr_TApply (f, tes, es, ct) ->
      tagged 17
        [ of_ident f; plist of_expr tes; plist of_expr es; of_can_throw ct ]
  | Expr_Concat (ws, es) -> tagged 18 [ plist of_expr ws; plist of_expr es ]
  | Expr_Array (a, i) -> tagged 19 [ of_expr a; of_expr i ]
  | Expr_Slice s -> tagged 20 [ of_slice s ]
  | Expr_Lit v -> tagged 21 [ of_value v ]

and of_change = function
  | Change_Field f -> tagged 0 [ of_ident f ]
  | Change_Slices ss -> tagged 1 [ plist of_slice ss ]

and of_slice = function
  | Slice_Single e -> tagged 0 [ of_expr e ]
  | Slice_HiLo (hi, lo) -> tagged 1 [ of_expr hi; of_expr lo ]
  | Slice_LoWd (lo, wd) -> tagged 2 [ of_expr lo; of_expr wd ]
  | Slice_HiWd (hi, wd) -> tagged 3 [ of_expr hi; of_expr wd ]
  | Slice_Element (lo, wd) -> tagged 4 [ of_expr lo; of_expr wd ]

and of_ixtype = function
  | Index_Enum e -> tagged 0 [ of_ident e ]
  | Index_Int e -> tagged 1 [ of_expr e ]

and of_ty = function
  | Type_Integer rs -> tagged 0 [ option (plist of_set_range) rs ]
  | Type_Bits (n, fs) ->
      tagged 1 [ of_expr n; plist (pair (plist of_slice) of_ident) fs ]
  | Type_Constructor (tc, es) -> tagged 2 [ of_ident tc; plist of_expr es ]
  | Type_OfExpr e -> tagged 3 [ of_expr e ]
  | Type_Array (ix, t) -> tagged 4 [ of_ixtype ix; of_ty t ]
  | Type_Tuple ts -> tagged 5 [ plist of_ty ts ]

and of_set_range = function
  | Set_Single e -> tagged 0 [ of_expr e ]
  | Set_Range (lo, hi) -> tagged 1 [ option of_expr lo; option of_expr hi ]

let rec of_lexpr = function
  | LExpr_Wildcard -> int 0
  | LExpr_Var v -> tagged 1 [ of_ident v ]
  | LExpr_Field (l, f) -> tagged 2 [ of_lexpr l; of_ident f ]
  | LExpr_Fields (l, fs) -> tagged 3 [ of_lexpr l; plist of_ident fs ]
  | LExpr_Slices (t, l, ss) ->
      tagged 4 [ of_ty t; of_lexpr l; plist of_slice ss ]
  | LExpr_BitTuple (ws, ls) -> tagged 5 [ plist of_expr ws; plist of_lexpr ls ]
  | LExpr_Tuple ls -> tagged 6 [ plist of_lexpr ls ]
  | LExpr_Array (l, i) -> tagged 7 [ of_lexpr l; of_expr i ]
  | LExpr_Write (f, tes, es, ct) ->
      tagged 8
        [ of_ident f; plist of_expr tes; plist of_expr es; of_can_throw ct ]
  | LExpr_ReadWrite (f, g, tes, es, ct) ->
      tagged 9
        [
          of_ident f;
          of_ident g;
          plist of_expr tes;
          plist of_expr es;
          of_can_throw ct;
        ]

let rec of_decl_item = function
  | DeclItem_Var (v, t) -> tagged 0 [ of_ident v; option of_ty t ]
  | DeclItem_Tuple ds -> tagged 1 [ plist of_decl_item ds ]
  | DeclItem_BitTuple fs -> tagged 2 [ plist (pair (option of_ident) of_ty) fs ]
  | DeclItem_Wildcard t -> tagged 3 [ option of_ty t ]

let of_direction = function Direction_Up -> int 0 | Direction_Down -> int 1
let of_block of_stmts (ss, l) = list [ of_stmts ss; of_loc l ]

let rec of_stmts ss = plist of_stmt ss

and of_catcher = function
  | Catcher_Guarded (v, tc, ss, l) ->
      tagged 0 [ of_ident v; of_ident tc; of_stmts ss; of_loc l ]

and of_stmt = function
  | Stmt_Block (ss, l) -> tagged 0 [ of_stmts ss; of_loc l ]
  | Stmt_VarDecl (c, d, e, l) ->
      tagged 1 [ bool c; of_decl_item d; of_expr e; of_loc l ]
  | Stmt_Assign (le, e, l) -> tagged 2 [ of_lexpr le; of_expr e; of_loc l ]
  | Stmt_Return (e, l) -> tagged 3 [ of_expr e; of_loc l ]
  | Stmt_Assert (e, l) -> tagged 4 [ of_expr e; of_loc l ]
  | Stmt_Throw (e, l) -> tagged 5 [ of_expr e; of_loc l ]
  | Stmt_UCall (f, args, ct, l) ->
      tagged 6
        [
          of_ident f;
          plist (pair (option of_ident) of_expr) args;
          of_can_throw ct;
          of_loc l;
        ]
  | Stmt_TCall (f, tes, es, ct, l) ->
      tagged 7
        [
          of_ident f;
          plist of_expr tes;
          plist of_expr es;
          of_can_throw ct;
          of_loc l;
        ]
  | Stmt_VarDeclsNoInit (vs, t, l) ->
      tagged 8 [ plist of_ident vs; of_ty t; of_loc l ]
  | Stmt_If (els, b, l) ->
      tagged 9 [ plist of_s_elsif els; of_block of_stmts b; of_loc l ]
  | Stmt_Case (e, t, alts, default, l) ->
      tagged 10
        [
          of_expr e;
          option of_ty t;
          plist of_alt alts;
          option (of_block of_stmts) default;
          of_loc l;
        ]
  | Stmt_For (v, t, start, dir, stop, ss, l) ->
      tagged 11
        [
          of_ident v;
          of_ty t;
          of_expr start;
          of_direction dir;
          of_expr stop;
          of_stmts ss;
          of_loc l;
        ]
  | Stmt_While (c, ss, l) -> tagged 12 [ of_expr c; of_stmts ss; of_loc l ]
  | Stmt_Repeat (ss, c, p, l) ->
      tagged 13 [ of_stmts ss; of_expr c; of_pos p; of_loc l ]
  | Stmt_Try (ss, p, cs, default, l) ->
      tagged 14
        [
          of_stmts ss;
          of_pos p;
          plist of_catcher cs;
          option (of_block of_stmts) default;
          of_loc l;
        ]

and of_s_elsif (c, ss, l) = list [ of_expr c; of_stmts ss; of_loc l ]

and of_alt = function
  | Alt_Alt (ps, guard, ss, l) ->
      tagged 0
        [ plist of_pattern ps; option of_expr guard; of_stmts ss; of_loc l ]

let of_function_type (f : function_type) =
  list
    [
      plist (pair of_ident (option of_ty)) f.parameters;
      plist
        (fun (v, t, d) -> list [ of_ident v; of_ty t; option of_expr d ])
        f.args;
      option (pair of_ident of_ty) f.setter_arg;
      of_ty f.rty;
      bool f.use_array_syntax;
      bool f.is_getter_setter;
      of_can_throw f.throws;
      bool f.is_builtin;
    ]

let of_declaration = function
  | Decl_BuiltinType (tc, l) -> tagged 0 [ of_ident tc; of_loc l ]
  | Decl_Forward (tc, l) -> tagged 1 [ of_ident tc; of_loc l ]
  | Decl_Record (tc, ps, fs, l) ->
      tagged 2
        [
          of_ident tc;
          plist of_ident ps;
          plist (pair of_ident of_ty) fs;
          of_loc l;
        ]
  | Decl_Exception (tc, fs, l) ->
      tagged 3 [ of_ident tc; plist (pair of_ident of_ty) fs; of_loc l ]
  | Decl_Typedef (tc, ps, t, l) ->
      tagged 4 [ of_ident tc; plist of_ident ps; of_ty t; of_loc l ]
  | Decl_Enum (tc, es, l) ->
      tagged 5 [ of_ident tc; plist of_ident es; of_loc l ]
  | Decl_Var (v, t, l) -> tagged 6 [ of_ident v; of_ty t; of_loc l ]
  | Decl_Const (v, t, e, l) ->
      tagged 7 [ of_ident v; option of_ty t; of_expr e; of_loc l ]
  | Decl_FunType (f, fty, l) ->
      tagged 8 [ of_ident f; of_function_type fty; of_loc l ]
  | Decl_FunDefn (f, fty, ss, l) ->
      tagged 9 [ of_ident f; of_function_type fty; of_stmts ss; of_loc l ]
  | Decl_FunInstance (f, ps, l) ->
      tagged 10
        [ of_ident f; plist (pair of_ident (option of_value)) ps; of_loc l ]
  | Decl_FunFFI (s, b, f, ps, l) ->
      tagged 11
        [
          str s;
          bool b;
          of_ident f;
          plist (pair of_ident of_value) ps;
          of_loc l;
        ]
  | Decl_VarFFI (s, b, v, l) ->
      tagged 12 [ str s; bool b; of_ident v; of_loc l ]
  | Decl_TypeFFI (s, b, tc, l) ->
      tagged 13 [ str s; bool b; of_ident tc; of_loc l ]
  | Decl_Operator1 (op, fs, l) ->
      tagged 14 [ of_unop op; plist of_ident fs; of_loc l ]
  | Decl_Operator2 (op, fs, l) ->
      tagged 15 [ of_binop op; plist of_ident fs; of_loc l ]
  | Decl_Config (v, t, e, l) ->
      tagged 16 [ of_ident v; of_ty t; of_expr e; of_loc l ]
  | Decl_Use (a, b, l) -> tagged 17 [ of_ident a; of_ident b; of_loc l ]

(** Returns the file that a name finds on a search path, as iii looks up the
    files it loads. *)
let find_file (paths : string list) (name : string) : string option =
  if Filename.is_relative name then
    List.find_map
      (fun dir ->
        let f = Filename.concat dir name in
        if Sys.file_exists f then Some f else None)
      paths
  else if Sys.file_exists name then Some name
  else None

(** Returns the shortest name that finds a file on a search path, or the
    name of the file when none does. *)
let relative_name (paths : string list) (file : string) : string =
  let candidates =
    List.filter_map
      (fun dir ->
        let prefix = Filename.concat dir "" in
        if String.starts_with ~prefix file then
          let n = String.length prefix in
          Some (String.sub file n (String.length file - n))
        else None)
      paths
  in
  candidates
  |> List.filter (fun name -> find_file paths name = Some file)
  |> List.sort (fun a b -> compare (String.length a) (String.length b))
  |> function name :: _ -> name | [] -> file

(** Passes the values of the serialization of declarations to [emit] in
    order, writing each file name of a position as [file_name] maps it.
    Returns the file names of positions in the order of their indices. *)
let encode ?(file_name = Fun.id) (emit : Msgpck.t -> unit)
    (ds : declaration list) : string array =
  Hashtbl.reset files;
  Dynarray.clear file_names;
  Hashtbl.reset idents;
  name_of_file := file_name;
  emit (list [ str "iii-ast"; int version ]);
  List.iter
    (fun d ->
      pending := [];
      let v = of_declaration d in
      List.iter emit (List.rev !pending);
      emit (list [ int 2; v ]))
    ds;
  Dynarray.to_array file_names

(** The inverse of [encode], which reads declarations back. Identifiers are
    interned by name and tag, so decoding in the process that loaded the
    specification returns the identifiers of its AST. *)
module Decode = struct
  let fail what = raise (Serialize_error ("malformed " ^ what))

  let to_int = function
    | Msgpck.Int i -> i
    | Int32 i | Uint32 i -> Int32.to_int i
    | Int64 i | Uint64 i -> Int64.to_int i
    | _ -> fail "integer"

  let to_str = function Msgpck.String s -> s | _ -> fail "string"
  let to_bool = function Msgpck.Bool b -> b | _ -> fail "boolean"
  let to_list = function Msgpck.List l -> l | _ -> fail "list"
  let to_bigint v = Z.of_string (to_str v)
  let opt f = function Msgpck.Nil -> None | v -> Some (f v)
  let lst f v = List.map f (to_list v)

  let pr fa fb v =
    match to_list v with [ a; b ] -> (fa a, fb b) | _ -> fail "pair"

  (* The constructor tag and fields of a variant. *)
  let variant v =
    match v with
    | Msgpck.List (t :: fields) -> (to_int t, fields)
    | v -> (to_int v, [])

  let files : string Dynarray.t = Dynarray.create ()
  let idents : Ident.t Dynarray.t = Dynarray.create ()
  let ident v = Dynarray.get idents (to_int v)

  let pos v : Lexing.position =
    match to_list v with
    | [ f; line; col; off ] ->
        let off = to_int off in
        {
          pos_fname = Dynarray.get files (to_int f);
          pos_lnum = to_int line;
          pos_bol = off - to_int col;
          pos_cnum = off;
        }
    | _ -> fail "position"

  let rec loc v : Loc.t =
    match variant v with
    | 0, [] -> Unknown
    | 1, [ s; l ] -> Int (to_str s, opt loc l)
    | 2, [ l ] -> Generated (loc l)
    | 3, [ p1; p2 ] -> Range (pos p1, pos p2)
    | _ -> fail "location"

  let rec value v : Value.value =
    match variant v with
    | 0, [ b ] -> VBool (to_bool b)
    | 1, [ e; i ] -> VEnum (ident e, to_int i)
    | 2, [ i ] -> VInt (to_bigint i)
    | 3, [ n; x ] -> VBits { n = to_int n; v = to_bigint x }
    | 4, [ n; x ] -> VIntN { n = to_int n; v = to_bigint x }
    | 5, [ n; x; m ] -> VMask { n = to_int n; v = to_bigint x; m = to_bigint m }
    | 6, [ lo; wd ] -> VSlice (to_bigint lo, to_bigint wd)
    | 7, [ s ] -> VString (to_str s)
    | 8, [ vs ] -> VTuple (lst value vs)
    | _ -> fail "value"

  let binop v : binop =
    match to_int v with
    | 0 -> Binop_Eq
    | 1 -> Binop_NtEq
    | 2 -> Binop_Gt
    | 3 -> Binop_GtEq
    | 4 -> Binop_Lt
    | 5 -> Binop_LtEq
    | 6 -> Binop_Plus
    | 7 -> Binop_Minus
    | 8 -> Binop_Multiply
    | 9 -> Binop_Divide
    | 10 -> Binop_Remainder
    | 11 -> Binop_Power
    | 12 -> Binop_ShiftL
    | 13 -> Binop_ShiftR
    | 14 -> Binop_AndThen
    | 15 -> Binop_OrElse
    | 16 -> Binop_Or
    | 17 -> Binop_Xor
    | 18 -> Binop_And
    | 19 -> Binop_Append
    | 20 -> Binop_DUMMY
    | 21 -> Binop_Quot
    | 22 -> Binop_Rem
    | 23 -> Binop_Div_exact
    | 24 -> Binop_Divrm
    | 25 -> Binop_Mod
    | 26 -> Binop_BoolImplies
    | _ -> fail "binary operator"

  let unop v : unop =
    match to_int v with
    | 0 -> Unop_Negate
    | 1 -> Unop_Not
    | _ -> fail "unary operator"

  let can_throw v : can_throw =
    match to_int v with
    | 0 -> NoThrow
    | 1 -> MayThrow
    | 2 -> AlwaysThrow
    | _ -> fail "exception marker"

  let rec pattern v : pattern =
    match variant v with
    | 0, [ x ] -> Pat_Lit (value x)
    | 1, [ c ] -> Pat_Const (ident c)
    | 2, [] -> Pat_Wildcard
    | 3, [ ps ] -> Pat_Tuple (lst pattern ps)
    | 4, [ ps ] -> Pat_Set (lst pattern ps)
    | 5, [ lo; hi ] -> Pat_Range (expr lo, expr hi)
    | 6, [ e ] -> Pat_Single (expr e)
    | _ -> fail "pattern"

  and expr v : expr =
    match variant v with
    | 0, [ els; e ] -> Expr_If (lst (pr expr expr) els, expr e)
    | 1, [ x; t; e1; e2 ] -> Expr_Let (ident x, ty t, expr e1, expr e2)
    | 2, [ e1; e2; l ] -> Expr_Assert (expr e1, expr e2, loc l)
    | 3, [ a; op; b ] -> Expr_Binop (expr a, binop op, expr b)
    | 4, [ op; e ] -> Expr_Unop (unop op, expr e)
    | 5, [ e; f ] -> Expr_Field (expr e, ident f)
    | 6, [ e; fs ] -> Expr_Fields (expr e, lst ident fs)
    | 7, [ t; e; ss ] -> Expr_Slices (ty t, expr e, lst slice ss)
    | 8, [ t; e; cs ] ->
        Expr_WithChanges (ty t, expr e, lst (pr change expr) cs)
    | 9, [ tc; tes; fas ] ->
        Expr_Record
          (ident tc, lst (pr (opt ident) expr) tes, lst (pr ident expr) fas)
    | 10, [ t; es ] -> Expr_ArrayInit (ty t, lst expr es)
    | 11, [ e; p ] -> Expr_In (expr e, pattern p)
    | 12, [ x ] -> Expr_Var (ident x)
    | 13, [ es ] -> Expr_Tuple (lst expr es)
    | 14, [ t ] -> Expr_Unknown (ty t)
    | 15, [ e; t ] -> Expr_AsType (expr e, ty t)
    | 16, [ f; b; args; ct ] ->
        Expr_UApply
          (expr f, to_bool b, lst (pr (opt ident) expr) args, can_throw ct)
    | 17, [ f; tes; es; ct ] ->
        Expr_TApply (ident f, lst expr tes, lst expr es, can_throw ct)
    | 18, [ ws; es ] -> Expr_Concat (lst expr ws, lst expr es)
    | 19, [ a; i ] -> Expr_Array (expr a, expr i)
    | 20, [ s ] -> Expr_Slice (slice s)
    | 21, [ x ] -> Expr_Lit (value x)
    | _ -> fail "expression"

  and change v : change =
    match variant v with
    | 0, [ f ] -> Change_Field (ident f)
    | 1, [ ss ] -> Change_Slices (lst slice ss)
    | _ -> fail "change"

  and slice v : slice =
    match variant v with
    | 0, [ e ] -> Slice_Single (expr e)
    | 1, [ a; b ] -> Slice_HiLo (expr a, expr b)
    | 2, [ a; b ] -> Slice_LoWd (expr a, expr b)
    | 3, [ a; b ] -> Slice_HiWd (expr a, expr b)
    | 4, [ a; b ] -> Slice_Element (expr a, expr b)
    | _ -> fail "slice"

  and ixtype v : ixtype =
    match variant v with
    | 0, [ e ] -> Index_Enum (ident e)
    | 1, [ e ] -> Index_Int (expr e)
    | _ -> fail "index type"

  and ty v : ty =
    match variant v with
    | 0, [ rs ] -> Type_Integer (opt (lst set_range) rs)
    | 1, [ n; fs ] -> Type_Bits (expr n, lst (pr (lst slice) ident) fs)
    | 2, [ tc; es ] -> Type_Constructor (ident tc, lst expr es)
    | 3, [ e ] -> Type_OfExpr (expr e)
    | 4, [ ix; t ] -> Type_Array (ixtype ix, ty t)
    | 5, [ ts ] -> Type_Tuple (lst ty ts)
    | _ -> fail "type"

  and set_range v : set_range =
    match variant v with
    | 0, [ e ] -> Set_Single (expr e)
    | 1, [ lo; hi ] -> Set_Range (opt expr lo, opt expr hi)
    | _ -> fail "set range"

  let rec lexpr v : lexpr =
    match variant v with
    | 0, [] -> LExpr_Wildcard
    | 1, [ x ] -> LExpr_Var (ident x)
    | 2, [ l; f ] -> LExpr_Field (lexpr l, ident f)
    | 3, [ l; fs ] -> LExpr_Fields (lexpr l, lst ident fs)
    | 4, [ t; l; ss ] -> LExpr_Slices (ty t, lexpr l, lst slice ss)
    | 5, [ ws; ls ] -> LExpr_BitTuple (lst expr ws, lst lexpr ls)
    | 6, [ ls ] -> LExpr_Tuple (lst lexpr ls)
    | 7, [ l; i ] -> LExpr_Array (lexpr l, expr i)
    | 8, [ f; tes; es; ct ] ->
        LExpr_Write (ident f, lst expr tes, lst expr es, can_throw ct)
    | 9, [ f; g; tes; es; ct ] ->
        LExpr_ReadWrite
          (ident f, ident g, lst expr tes, lst expr es, can_throw ct)
    | _ -> fail "l-expression"

  let rec decl_item v : decl_item =
    match variant v with
    | 0, [ x; t ] -> DeclItem_Var (ident x, opt ty t)
    | 1, [ ds ] -> DeclItem_Tuple (lst decl_item ds)
    | 2, [ fs ] -> DeclItem_BitTuple (lst (pr (opt ident) ty) fs)
    | 3, [ t ] -> DeclItem_Wildcard (opt ty t)
    | _ -> fail "declaration item"

  let direction v : direction =
    match to_int v with
    | 0 -> Direction_Up
    | 1 -> Direction_Down
    | _ -> fail "direction"

  let rec stmts v = lst stmt v
  and block v = pr stmts loc v

  and catcher v : catcher =
    match variant v with
    | 0, [ x; tc; ss; l ] ->
        Catcher_Guarded (ident x, ident tc, stmts ss, loc l)
    | _ -> fail "catcher"

  and stmt v : stmt =
    match variant v with
    | 0, [ ss; l ] -> Stmt_Block (stmts ss, loc l)
    | 1, [ c; d; e; l ] -> Stmt_VarDecl (to_bool c, decl_item d, expr e, loc l)
    | 2, [ le; e; l ] -> Stmt_Assign (lexpr le, expr e, loc l)
    | 3, [ e; l ] -> Stmt_Return (expr e, loc l)
    | 4, [ e; l ] -> Stmt_Assert (expr e, loc l)
    | 5, [ e; l ] -> Stmt_Throw (expr e, loc l)
    | 6, [ f; args; ct; l ] ->
        Stmt_UCall
          (ident f, lst (pr (opt ident) expr) args, can_throw ct, loc l)
    | 7, [ f; tes; es; ct; l ] ->
        Stmt_TCall (ident f, lst expr tes, lst expr es, can_throw ct, loc l)
    | 8, [ xs; t; l ] -> Stmt_VarDeclsNoInit (lst ident xs, ty t, loc l)
    | 9, [ els; b; l ] -> Stmt_If (lst s_elsif els, block b, loc l)
    | 10, [ e; t; alts; d; l ] ->
        Stmt_Case (expr e, opt ty t, lst alt alts, opt block d, loc l)
    | 11, [ x; t; start; dir; stop; ss; l ] ->
        Stmt_For
          (ident x, ty t, expr start, direction dir, expr stop, stmts ss, loc l)
    | 12, [ c; ss; l ] -> Stmt_While (expr c, stmts ss, loc l)
    | 13, [ ss; c; p; l ] -> Stmt_Repeat (stmts ss, expr c, pos p, loc l)
    | 14, [ ss; p; cs; d; l ] ->
        Stmt_Try (stmts ss, pos p, lst catcher cs, opt block d, loc l)
    | _ -> fail "statement"

  and s_elsif v =
    match to_list v with
    | [ c; ss; l ] -> (expr c, stmts ss, loc l)
    | _ -> fail "elsif"

  and alt v : alt =
    match variant v with
    | 0, [ ps; g; ss; l ] ->
        Alt_Alt (lst pattern ps, opt expr g, stmts ss, loc l)
    | _ -> fail "alternative"

  let function_type v : function_type =
    match to_list v with
    | [ ps; args; setter; rty; arr; gs; throws; builtin ] ->
        {
          parameters = lst (pr ident (opt ty)) ps;
          args =
            lst
              (fun a ->
                match to_list a with
                | [ x; t; d ] -> (ident x, ty t, opt expr d)
                | _ -> fail "argument")
              args;
          setter_arg = opt (pr ident ty) setter;
          rty = ty rty;
          use_array_syntax = to_bool arr;
          is_getter_setter = to_bool gs;
          throws = can_throw throws;
          is_builtin = to_bool builtin;
        }
    | _ -> fail "function type"

  let declaration v : declaration =
    match variant v with
    | 0, [ tc; l ] -> Decl_BuiltinType (ident tc, loc l)
    | 1, [ tc; l ] -> Decl_Forward (ident tc, loc l)
    | 2, [ tc; ps; fs; l ] ->
        Decl_Record (ident tc, lst ident ps, lst (pr ident ty) fs, loc l)
    | 3, [ tc; fs; l ] -> Decl_Exception (ident tc, lst (pr ident ty) fs, loc l)
    | 4, [ tc; ps; t; l ] -> Decl_Typedef (ident tc, lst ident ps, ty t, loc l)
    | 5, [ tc; es; l ] -> Decl_Enum (ident tc, lst ident es, loc l)
    | 6, [ x; t; l ] -> Decl_Var (ident x, ty t, loc l)
    | 7, [ x; t; e; l ] -> Decl_Const (ident x, opt ty t, expr e, loc l)
    | 8, [ f; fty; l ] -> Decl_FunType (ident f, function_type fty, loc l)
    | 9, [ f; fty; ss; l ] ->
        Decl_FunDefn (ident f, function_type fty, stmts ss, loc l)
    | 10, [ f; ps; l ] ->
        Decl_FunInstance (ident f, lst (pr ident (opt value)) ps, loc l)
    | 11, [ s; b; f; ps; l ] ->
        Decl_FunFFI
          (to_str s, to_bool b, ident f, lst (pr ident value) ps, loc l)
    | 12, [ s; b; x; l ] -> Decl_VarFFI (to_str s, to_bool b, ident x, loc l)
    | 13, [ s; b; tc; l ] -> Decl_TypeFFI (to_str s, to_bool b, ident tc, loc l)
    | 14, [ op; fs; l ] -> Decl_Operator1 (unop op, lst ident fs, loc l)
    | 15, [ op; fs; l ] -> Decl_Operator2 (binop op, lst ident fs, loc l)
    | 16, [ x; t; e; l ] -> Decl_Config (ident x, ty t, expr e, loc l)
    | 17, [ a; b; l ] -> Decl_Use (ident a, ident b, loc l)
    | _ -> fail "declaration"

  let ident_entry v =
    match to_list v with
    | [ name; Msgpck.Nil ] -> Ident.mk_ident (to_str name)
    | [ name; tag ] ->
        let root = Ident.mk_fident (to_str name) in
        Ident.mk_fident_with_tag root ~tag:(to_int tag)
    | _ -> fail "identifier"

  (** Returns the declarations of a serialization, with the file of each
      position as [file_name] maps its index and written name. *)
  let decode ?(file_name = fun _ name -> name) (vs : Msgpck.t list) :
      declaration list =
    Dynarray.clear files;
    Dynarray.clear idents;
    match vs with
    | Msgpck.List [ String "iii-ast"; v ] :: entries when to_int v = version ->
        List.filter_map
          (fun e ->
            match to_list e with
            | [ k; x ] -> (
                match to_int k with
                | 0 ->
                    let i = Dynarray.length files in
                    Dynarray.add_last files (file_name i (to_str x));
                    None
                | 1 ->
                    Dynarray.add_last idents (ident_entry x);
                    None
                | 2 -> Some (declaration x)
                | _ -> fail "entry kind")
            | _ -> fail "entry")
          entries
    | _ -> fail "header"
end

(** Prints declarations in OCaml constructor syntax, one declaration per
    line, for comparison with the printer of a reader of the serialization.
    The output follows the structure of the serialization: a constructor is
    its name, or its name followed by its arguments in parentheses, with the
    arguments of the serialization. Lists are their elements in brackets
    separated by semicolons and spaces, options [None] or [Some (x)], tuples
    [(a, b)], and function types records with the field names of isa_ast.ml.
    Identifiers print as strings of their names with the tag after a dot,
    strings with the escapes of OCaml, and a position as
    [(file, line, column, offset)], with the file name of the serialization. *)
module Dump = struct
  open Printf

  let file_name : (string -> string) ref = ref Fun.id
  let add = Buffer.add_string

  let ctor b name args =
    add b name;
    match args with
    | [] -> ()
    | first :: rest ->
        add b " (";
        first b;
        List.iter
          (fun f ->
            add b ", ";
            f b)
          rest;
        add b ")"

  let list f xs b =
    add b "[";
    List.iteri
      (fun i x ->
        if i > 0 then add b "; ";
        f x b)
      xs;
    add b "]"

  let option f x b =
    match x with
    | None -> add b "None"
    | Some x ->
        add b "Some (";
        f x b;
        add b ")"

  let tuple fs b =
    add b "(";
    List.iteri
      (fun i f ->
        if i > 0 then add b ", ";
        f b)
      fs;
    add b ")"

  let pair fa fb (x, y) = tuple [ fa x; fb y ]
  let string s b = bprintf b "%S" s
  let int i b = bprintf b "%d" i
  let bool x b = bprintf b "%B" x
  let bigint z b = add b (Z.to_string z)
  let ident x b = string (Ident.to_string x) b

  let pos (p : Lexing.position) =
    tuple
      [
        string (!file_name p.pos_fname);
        int p.pos_lnum;
        int (p.pos_cnum - p.pos_bol);
        int p.pos_cnum;
      ]

  let rec loc (l : Loc.t) b =
    match l with
    | Unknown -> ctor b "Unknown" []
    | Int (s, l) -> ctor b "Int" [ string s; option loc l ]
    | Generated l -> ctor b "Generated" [ loc l ]
    | Range (p1, p2) -> ctor b "Range" [ pos p1; pos p2 ]

  let rec value (v : Value.value) b =
    match v with
    | VBool x -> ctor b "VBool" [ bool x ]
    | VEnum (e, i) -> ctor b "VEnum" [ ident e; int i ]
    | VInt i -> ctor b "VInt" [ bigint i ]
    | VBits x -> ctor b "VBits" [ int x.n; bigint x.v ]
    | VIntN x -> ctor b "VIntN" [ int x.n; bigint x.v ]
    | VMask m -> ctor b "VMask" [ int m.n; bigint m.v; bigint m.m ]
    | VSlice (lo, wd) -> ctor b "VSlice" [ bigint lo; bigint wd ]
    | VString s -> ctor b "VString" [ string s ]
    | VTuple vs -> ctor b "VTuple" [ list value vs ]
    | v ->
        raise
          (Serialize_error
             ("value without a literal form: " ^ Value.string_of_value v))

  let binop (op : binop) b =
    add b
      (match op with
      | Binop_Eq -> "Binop_Eq"
      | Binop_NtEq -> "Binop_NtEq"
      | Binop_Gt -> "Binop_Gt"
      | Binop_GtEq -> "Binop_GtEq"
      | Binop_Lt -> "Binop_Lt"
      | Binop_LtEq -> "Binop_LtEq"
      | Binop_Plus -> "Binop_Plus"
      | Binop_Minus -> "Binop_Minus"
      | Binop_Multiply -> "Binop_Multiply"
      | Binop_Divide -> "Binop_Divide"
      | Binop_Remainder -> "Binop_Remainder"
      | Binop_Power -> "Binop_Power"
      | Binop_ShiftL -> "Binop_ShiftL"
      | Binop_ShiftR -> "Binop_ShiftR"
      | Binop_AndThen -> "Binop_AndThen"
      | Binop_OrElse -> "Binop_OrElse"
      | Binop_Or -> "Binop_Or"
      | Binop_Xor -> "Binop_Xor"
      | Binop_And -> "Binop_And"
      | Binop_Append -> "Binop_Append"
      | Binop_DUMMY -> "Binop_DUMMY"
      | Binop_Quot -> "Binop_Quot"
      | Binop_Rem -> "Binop_Rem"
      | Binop_Div_exact -> "Binop_Div_exact"
      | Binop_Divrm -> "Binop_Divrm"
      | Binop_Mod -> "Binop_Mod"
      | Binop_BoolImplies -> "Binop_BoolImplies")

  let unop op b =
    add b (match op with Unop_Negate -> "Unop_Negate" | Unop_Not -> "Unop_Not")

  let can_throw ct b =
    add b
      (match ct with
      | NoThrow -> "NoThrow"
      | MayThrow -> "MayThrow"
      | AlwaysThrow -> "AlwaysThrow")

  let rec pattern p b =
    match p with
    | Pat_Lit v -> ctor b "Pat_Lit" [ value v ]
    | Pat_Const c -> ctor b "Pat_Const" [ ident c ]
    | Pat_Wildcard -> ctor b "Pat_Wildcard" []
    | Pat_Tuple ps -> ctor b "Pat_Tuple" [ list pattern ps ]
    | Pat_Set ps -> ctor b "Pat_Set" [ list pattern ps ]
    | Pat_Range (lo, hi) -> ctor b "Pat_Range" [ expr lo; expr hi ]
    | Pat_Single e -> ctor b "Pat_Single" [ expr e ]

  and args xs = list (pair (option ident) expr) xs

  and expr e b =
    match e with
    | Expr_If (els, e) -> ctor b "Expr_If" [ list (pair expr expr) els; expr e ]
    | Expr_Let (v, t, e1, e2) ->
        ctor b "Expr_Let" [ ident v; ty t; expr e1; expr e2 ]
    | Expr_Assert (e1, e2, l) ->
        ctor b "Expr_Assert" [ expr e1; expr e2; loc l ]
    | Expr_Binop (x, op, y) -> ctor b "Expr_Binop" [ expr x; binop op; expr y ]
    | Expr_Unop (op, e) -> ctor b "Expr_Unop" [ unop op; expr e ]
    | Expr_Field (e, f) -> ctor b "Expr_Field" [ expr e; ident f ]
    | Expr_Fields (e, fs) -> ctor b "Expr_Fields" [ expr e; list ident fs ]
    | Expr_Slices (t, e, ss) ->
        ctor b "Expr_Slices" [ ty t; expr e; list slice ss ]
    | Expr_WithChanges (t, e, cs) ->
        ctor b "Expr_WithChanges" [ ty t; expr e; list (pair change expr) cs ]
    | Expr_Record (tc, tes, fas) ->
        ctor b "Expr_Record"
          [ ident tc; args tes; list (pair ident expr) fas ]
    | Expr_ArrayInit (t, es) -> ctor b "Expr_ArrayInit" [ ty t; list expr es ]
    | Expr_In (e, p) -> ctor b "Expr_In" [ expr e; pattern p ]
    | Expr_Var v -> ctor b "Expr_Var" [ ident v ]
    | Expr_Tuple es -> ctor b "Expr_Tuple" [ list expr es ]
    | Expr_Unknown t -> ctor b "Expr_Unknown" [ ty t ]
    | Expr_AsType (e, t) -> ctor b "Expr_AsType" [ expr e; ty t ]
    | Expr_UApply (f, x, xs, ct) ->
        ctor b "Expr_UApply" [ expr f; bool x; args xs; can_throw ct ]
    | Expr_TApply (f, tes, es, ct) ->
        ctor b "Expr_TApply"
          [ ident f; list expr tes; list expr es; can_throw ct ]
    | Expr_Concat (ws, es) ->
        ctor b "Expr_Concat" [ list expr ws; list expr es ]
    | Expr_Array (a, i) -> ctor b "Expr_Array" [ expr a; expr i ]
    | Expr_Slice s -> ctor b "Expr_Slice" [ slice s ]
    | Expr_Lit v -> ctor b "Expr_Lit" [ value v ]

  and change c b =
    match c with
    | Change_Field f -> ctor b "Change_Field" [ ident f ]
    | Change_Slices ss -> ctor b "Change_Slices" [ list slice ss ]

  and slice s b =
    match s with
    | Slice_Single e -> ctor b "Slice_Single" [ expr e ]
    | Slice_HiLo (x, y) -> ctor b "Slice_HiLo" [ expr x; expr y ]
    | Slice_LoWd (x, y) -> ctor b "Slice_LoWd" [ expr x; expr y ]
    | Slice_HiWd (x, y) -> ctor b "Slice_HiWd" [ expr x; expr y ]
    | Slice_Element (x, y) -> ctor b "Slice_Element" [ expr x; expr y ]

  and ixtype ix b =
    match ix with
    | Index_Enum e -> ctor b "Index_Enum" [ ident e ]
    | Index_Int e -> ctor b "Index_Int" [ expr e ]

  and ty t b =
    match t with
    | Type_Integer rs -> ctor b "Type_Integer" [ option (list set_range) rs ]
    | Type_Bits (n, fs) ->
        ctor b "Type_Bits" [ expr n; list (pair (list slice) ident) fs ]
    | Type_Constructor (tc, es) ->
        ctor b "Type_Constructor" [ ident tc; list expr es ]
    | Type_OfExpr e -> ctor b "Type_OfExpr" [ expr e ]
    | Type_Array (ix, t) -> ctor b "Type_Array" [ ixtype ix; ty t ]
    | Type_Tuple ts -> ctor b "Type_Tuple" [ list ty ts ]

  and set_range r b =
    match r with
    | Set_Single e -> ctor b "Set_Single" [ expr e ]
    | Set_Range (lo, hi) ->
        ctor b "Set_Range" [ option expr lo; option expr hi ]

  let rec lexpr l b =
    match l with
    | LExpr_Wildcard -> ctor b "LExpr_Wildcard" []
    | LExpr_Var v -> ctor b "LExpr_Var" [ ident v ]
    | LExpr_Field (l, f) -> ctor b "LExpr_Field" [ lexpr l; ident f ]
    | LExpr_Fields (l, fs) -> ctor b "LExpr_Fields" [ lexpr l; list ident fs ]
    | LExpr_Slices (t, l, ss) ->
        ctor b "LExpr_Slices" [ ty t; lexpr l; list slice ss ]
    | LExpr_BitTuple (ws, ls) ->
        ctor b "LExpr_BitTuple" [ list expr ws; list lexpr ls ]
    | LExpr_Tuple ls -> ctor b "LExpr_Tuple" [ list lexpr ls ]
    | LExpr_Array (l, i) -> ctor b "LExpr_Array" [ lexpr l; expr i ]
    | LExpr_Write (f, tes, es, ct) ->
        ctor b "LExpr_Write"
          [ ident f; list expr tes; list expr es; can_throw ct ]
    | LExpr_ReadWrite (f, g, tes, es, ct) ->
        ctor b "LExpr_ReadWrite"
          [ ident f; ident g; list expr tes; list expr es; can_throw ct ]

  let rec decl_item d b =
    match d with
    | DeclItem_Var (v, t) -> ctor b "DeclItem_Var" [ ident v; option ty t ]
    | DeclItem_Tuple ds -> ctor b "DeclItem_Tuple" [ list decl_item ds ]
    | DeclItem_BitTuple fs ->
        ctor b "DeclItem_BitTuple" [ list (pair (option ident) ty) fs ]
    | DeclItem_Wildcard t -> ctor b "DeclItem_Wildcard" [ option ty t ]

  let direction d b =
    add b
      (match d with
      | Direction_Up -> "Direction_Up"
      | Direction_Down -> "Direction_Down")

  let rec stmts ss = list stmt ss
  and block (ss, l) = tuple [ stmts ss; loc l ]

  and catcher c b =
    match c with
    | Catcher_Guarded (v, tc, ss, l) ->
        ctor b "Catcher_Guarded" [ ident v; ident tc; stmts ss; loc l ]

  and stmt s b =
    match s with
    | Stmt_Block (ss, l) -> ctor b "Stmt_Block" [ stmts ss; loc l ]
    | Stmt_VarDecl (c, d, e, l) ->
        ctor b "Stmt_VarDecl" [ bool c; decl_item d; expr e; loc l ]
    | Stmt_Assign (le, e, l) -> ctor b "Stmt_Assign" [ lexpr le; expr e; loc l ]
    | Stmt_Return (e, l) -> ctor b "Stmt_Return" [ expr e; loc l ]
    | Stmt_Assert (e, l) -> ctor b "Stmt_Assert" [ expr e; loc l ]
    | Stmt_Throw (e, l) -> ctor b "Stmt_Throw" [ expr e; loc l ]
    | Stmt_UCall (f, xs, ct, l) ->
        ctor b "Stmt_UCall" [ ident f; args xs; can_throw ct; loc l ]
    | Stmt_TCall (f, tes, es, ct, l) ->
        ctor b "Stmt_TCall"
          [ ident f; list expr tes; list expr es; can_throw ct; loc l ]
    | Stmt_VarDeclsNoInit (vs, t, l) ->
        ctor b "Stmt_VarDeclsNoInit" [ list ident vs; ty t; loc l ]
    | Stmt_If (els, e, l) ->
        ctor b "Stmt_If" [ list s_elsif els; block e; loc l ]
    | Stmt_Case (e, t, alts, d, l) ->
        ctor b "Stmt_Case"
          [ expr e; option ty t; list alt alts; option block d; loc l ]
    | Stmt_For (v, t, start, dir, stop, ss, l) ->
        ctor b "Stmt_For"
          [
            ident v;
            ty t;
            expr start;
            direction dir;
            expr stop;
            stmts ss;
            loc l;
          ]
    | Stmt_While (c, ss, l) -> ctor b "Stmt_While" [ expr c; stmts ss; loc l ]
    | Stmt_Repeat (ss, c, p, l) ->
        ctor b "Stmt_Repeat" [ stmts ss; expr c; pos p; loc l ]
    | Stmt_Try (ss, p, cs, d, l) ->
        ctor b "Stmt_Try"
          [ stmts ss; pos p; list catcher cs; option block d; loc l ]

  and s_elsif (c, ss, l) = tuple [ expr c; stmts ss; loc l ]

  and alt a b =
    match a with
    | Alt_Alt (ps, g, ss, l) ->
        ctor b "Alt_Alt" [ list pattern ps; option expr g; stmts ss; loc l ]

  let function_type (f : function_type) b =
    let field name print first =
      if not first then add b "; ";
      add b name;
      add b " = ";
      print b
    in
    add b "{";
    field "parameters" (list (pair ident (option ty)) f.parameters) true;
    field "args"
      (list (fun (v, t, d) -> tuple [ ident v; ty t; option expr d ]) f.args)
      false;
    field "setter_arg" (option (pair ident ty) f.setter_arg) false;
    field "rty" (ty f.rty) false;
    field "use_array_syntax" (bool f.use_array_syntax) false;
    field "is_getter_setter" (bool f.is_getter_setter) false;
    field "throws" (can_throw f.throws) false;
    field "is_builtin" (bool f.is_builtin) false;
    add b "}"

  let declaration d b =
    match d with
    | Decl_BuiltinType (tc, l) -> ctor b "Decl_BuiltinType" [ ident tc; loc l ]
    | Decl_Forward (tc, l) -> ctor b "Decl_Forward" [ ident tc; loc l ]
    | Decl_Record (tc, ps, fs, l) ->
        ctor b "Decl_Record"
          [ ident tc; list ident ps; list (pair ident ty) fs; loc l ]
    | Decl_Exception (tc, fs, l) ->
        ctor b "Decl_Exception" [ ident tc; list (pair ident ty) fs; loc l ]
    | Decl_Typedef (tc, ps, t, l) ->
        ctor b "Decl_Typedef" [ ident tc; list ident ps; ty t; loc l ]
    | Decl_Enum (tc, es, l) ->
        ctor b "Decl_Enum" [ ident tc; list ident es; loc l ]
    | Decl_Var (v, t, l) -> ctor b "Decl_Var" [ ident v; ty t; loc l ]
    | Decl_Const (v, t, e, l) ->
        ctor b "Decl_Const" [ ident v; option ty t; expr e; loc l ]
    | Decl_FunType (f, fty, l) ->
        ctor b "Decl_FunType" [ ident f; function_type fty; loc l ]
    | Decl_FunDefn (f, fty, ss, l) ->
        ctor b "Decl_FunDefn" [ ident f; function_type fty; stmts ss; loc l ]
    | Decl_FunInstance (f, ps, l) ->
        ctor b "Decl_FunInstance"
          [ ident f; list (pair ident (option value)) ps; loc l ]
    | Decl_FunFFI (s, x, f, ps, l) ->
        ctor b "Decl_FunFFI"
          [ string s; bool x; ident f; list (pair ident value) ps; loc l ]
    | Decl_VarFFI (s, x, v, l) ->
        ctor b "Decl_VarFFI" [ string s; bool x; ident v; loc l ]
    | Decl_TypeFFI (s, x, tc, l) ->
        ctor b "Decl_TypeFFI" [ string s; bool x; ident tc; loc l ]
    | Decl_Operator1 (op, fs, l) ->
        ctor b "Decl_Operator1" [ unop op; list ident fs; loc l ]
    | Decl_Operator2 (op, fs, l) ->
        ctor b "Decl_Operator2" [ binop op; list ident fs; loc l ]
    | Decl_Config (v, t, e, l) ->
        ctor b "Decl_Config" [ ident v; ty t; expr e; loc l ]
    | Decl_Use (x, y, l) -> ctor b "Decl_Use" [ ident x; ident y; loc l ]

  (** Writes the dump of declarations to a channel, with each file name of a
      position as [names] maps it. *)
  let output ?(names = Fun.id) oc ds =
    file_name := names;
    let b = Buffer.create 65536 in
    List.iter
      (fun d ->
        declaration d b;
        Buffer.add_char b '\n';
        Buffer.output_buffer oc b;
        Buffer.clear b)
      ds
end

let usage =
  "usage: iii-serialize [options] -o OUTPUT FILE...\n\
  \       iii-serialize --decode INPUT --dump FILE\n\n\
   Loads stdlib.isa and the files from the directories of ISA_PATH, as iii \
   does, and writes the serialized typed AST to OUTPUT. With --decode, reads \
   a serialization instead and writes its dump.\n"

let () =
  let output = ref "" in
  let verify = ref false in
  let dump = ref "" in
  let decode = ref "" in
  let legacy_prelude = ref false in
  let filenames = ref [] in
  let options =
    Arg.align
      [
        ("-o", Arg.Set_string output, "FILE Write the serialization to FILE");
        ( "--dump",
          Arg.Set_string dump,
          "FILE Write the declarations in OCaml constructor syntax to FILE" );
        ( "--decode",
          Arg.Set_string decode,
          "FILE Read the serialization FILE instead of loading files" );
        ( "--verify",
          Arg.Set verify,
          " Decode the serialization and check that it equals the AST" );
        ( "--legacy-prelude",
          Arg.Set legacy_prelude,
          " Enable use of legacy ISA function names" );
        ( "--lang-hex-is-bits",
          Arg.Set Isa_lexer.lang_hex_is_bits,
          " Hex literals have type Bits()" );
        ( "--lang-hex-is-int",
          Arg.Clear Isa_lexer.lang_hex_is_bits,
          " Hex literals have type Integer" );
        ( "--max-errors",
          Arg.Set_int Tcheck.max_errors,
          "N Maximum number of typechecker errors" );
        ( "--check-exception-markers",
          Arg.Set Global_checks.check_defn_markers,
          " Check that function definitions have correct exception markers" );
        ( "--check-call-markers",
          Arg.Set Global_checks.check_call_markers,
          " Check that function calls have correct exception markers" );
        ( "--check-constraints",
          Arg.Set Tcheck.enable_constraint_checks,
          " Check type constraints" );
        ( "--runtime-checks",
          Arg.Set Tcheck.enable_runtime_checks,
          " Insert runtime checks" );
      ]
  in
  Arg.parse options (fun f -> filenames := !filenames @ [ f ]) usage;
  if !decode <> "" then (
    if !dump = "" || !output <> "" || !filenames <> [] then (
      prerr_string (Arg.usage_string options usage);
      exit 2);
    try
      let data = In_channel.with_open_bin !decode In_channel.input_all in
      let _, values = Msgpck.String.read_all data in
      let ds = Decode.decode values in
      Out_channel.with_open_bin !dump (fun oc -> Dump.output oc ds);
      exit 0
    with
    | Serialize_error msg | Failure msg | Invalid_argument msg | Sys_error msg
    ->
      prerr_endline ("iii-serialize: " ^ msg);
      exit 1);
  if !output = "" then (
    prerr_string (Arg.usage_string options usage);
    exit 2);
  let paths =
    Option.value (Sys.getenv_opt "ISA_PATH") ~default:"."
    |> String.split_on_char ':'
  in
  let prelude_files = if !legacy_prelude then [ "old_prelude.asl" ] else [] in
  let temp = !output ^ ".tmp" in
  let fail () =
    if Sys.file_exists temp then Sys.remove temp;
    exit 1
  in
  try
    let stdlib = LoadISA.read_file paths "stdlib.isa" true false in
    let prelude =
      List.concat_map (fun f -> LoadISA.read_file paths f true false)
        prelude_files
    in
    let ds = LoadISA.read_files paths !filenames false in
    let ds = Global_checks.check_decls (stdlib @ prelude @ ds) in
    let loaded = Hashtbl.create 16 in
    List.iter
      (fun name ->
        Option.iter
          (fun file -> Hashtbl.replace loaded file (relative_name paths file))
          (find_file paths name))
      (("stdlib.isa" :: prelude_files) @ !filenames);
    let file_name file =
      Option.value (Hashtbl.find_opt loaded file) ~default:file
    in
    let buf = Buffer.create 4096 in
    let oc = open_out_bin temp in
    let written = ref [] in
    let files =
      encode ~file_name
        (fun v ->
          ignore (Msgpck.StringBuf.write buf v);
          Buffer.output_buffer oc buf;
          Buffer.clear buf;
          if !verify then written := v :: !written)
        ds
    in
    close_out oc;
    if !verify then (
      let file_name i _ = files.(i) in
      if Decode.decode ~file_name (List.rev !written) <> ds then (
        prerr_endline "iii-serialize: the decoded AST differs from the AST";
        fail ());
      let data = In_channel.with_open_bin temp In_channel.input_all in
      let _, values = Msgpck.String.read_all data in
      if Decode.decode ~file_name values <> ds then (
        prerr_endline "iii-serialize: the AST read from the output differs";
        fail ()));
    if !dump <> "" then
      Out_channel.with_open_bin !dump (fun oc ->
          Dump.output ~names:file_name oc ds);
    Sys.rename temp !output
  with
  | Serialize_error msg ->
      prerr_endline ("iii-serialize: " ^ msg);
      fail ()
  | e ->
      Error.print_exception e;
      fail ()
