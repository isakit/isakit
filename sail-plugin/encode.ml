(* Binary serialization of typed Sail ASTs using MessagePack.

   The output is a stream of self-contained MessagePack values. The first value
   is the header ["sail-ast", version, sail_version]. Every following value is
   an entry [kind, payload]:
   - kind 0 defines the next file index with a file name,
   - kind 1 defines the next type index with a type,
   - kind 2 is a top-level definition.

   File and type indices count from zero in order of definition. A file or type
   is always defined before its first use, and types are deduplicated
   structurally. Every field of type typ is a type index. Only annotations and
   definition annotations carry positions.

   A position is [file, start_line, start_col, end_line, end_col] or nil, with
   lines counted from one and columns as byte offsets counted from zero. A file
   name is as Sail received it, relative to the directory Sail ran in, with two
   exceptions. A file of the Sail installation is written as "sail:" followed
   by its path relative to the installation directory, and a file that Sail
   embeds instead of reading from disk is written as "virtual:" followed by its
   name. Positions in the empty file that Sail uses for generated code are nil.
   The argument of a pragma that names a file of the Sail installation, such
   as include_start, is written with the same "sail:" prefix.

   A definition is [def_annot, desc]. A definition annotation is
   [pos, doc, attrs, private], with doc either nil or [contents, kind] where
   kind is 0 for a block comment and 1 for a line comment. Function clauses,
   mapping clauses, union constructors, record fields, bitfield fields, and
   enumeration members start with their definition annotation.

   Every annotation of the AST, which pairs a location with what the type
   checker inferred, is encoded as [pos, type, attrs, inst]. Here type is the
   index of the inferred type or nil, attrs is the list of attributes or nil
   when there are none, and inst is the instantiation of the type-kinded
   variables of a called function as a list of [kid, type] pairs, or nil when
   there is none. An attribute is [name, data] with data nil when absent.
   Patterns, mapping patterns, expressions, and l-expressions are encoded as
   [pos, desc, type, attrs, inst]. Other annotated nodes start with their
   annotation, after the definition annotation for function and mapping
   clauses. The annotation of a clause takes its position from the definition
   annotation of the clause. Loop measures of a termination_measure definition
   carry positions but no types, attributes, or instantiations.

   A match whose last arm has a match as its body is encoded as a single chain
   node with expression tag 34, so that the nesting depth of decoders stays
   bounded. Consider the sequence of matches M0, M1, ..., Mn in which each Mi+1
   is the body of the last arm of Mi and the last arm of Mn does not have a
   match as its body. The chain node is [34, scrutinee, arms, links, final],
   where scrutinee and arms belong to M0, links holds
   [annot, scrutinee, arms] for each of M1 to Mn-1, and final is
   Mn, encoded as an ordinary expression. The last arm of every match in the
   arms and links is encoded with a nil body, which stands for the next match
   of the sequence.

   Variants are encoded as an integer tag for constant constructors and as a
   list starting with the integer tag otherwise, with these exceptions. An
   identifier is a string for a plain name, a one-element list holding the
   name for an operator, 0 for And_bool, and 1 for Or_bool. A kind variable is
   its name as a string. Optional values, such as a struct name, a type
   annotation, a loop measure, or a guard, are nil when absent. Visibility and
   the wildcard of a struct pattern are booleans. Integers are MessagePack
   integers when they fit in 63 bits and decimal strings otherwise. *)

open Libsail
open Ast
open Ast_defs
open Ast_util
open Ast_compare

let version = 1

let int i = Msgpck.Int i
let str s = Msgpck.String s
let list l = Msgpck.List l
let bool b = Msgpck.Bool b
let nil = Msgpck.Nil
let tagged t fields = list (int t :: fields)
let option f = function None -> nil | Some x -> f x
let plist f xs = list (List.map f xs)

let sail_dir = ref ""
let pending : Msgpck.t list ref = ref []
let files : (string, int) Hashtbl.t = Hashtbl.create 64
let types : (string, int) Hashtbl.t = Hashtbl.create 4096

let intern table kind v key =
  match Hashtbl.find_opt table key with
  | Some i -> i
  | None ->
      let i = Hashtbl.length table in
      Hashtbl.add table key i;
      pending := list [int kind; v] :: !pending;
      i

let min_int63 = Nat_big_num.of_int min_int
let max_int63 = Nat_big_num.of_int max_int

let num n =
  if Nat_big_num.less_equal min_int63 n && Nat_big_num.less_equal n max_int63 then int (Nat_big_num.to_int n)
  else str (Nat_big_num.to_string n)

let relative_to_sail name =
  let prefix = !sail_dir ^ "/" in
  let n = String.length prefix in
  if String.length name > n && String.sub name 0 n = prefix then "sail:" ^ String.sub name n (String.length name - n)
  else name

let file_name handle =
  let path = Sail_file.to_path handle in
  let name = Sail_file.Path.to_string path in
  if Sail_file.Path.is_virtual path then "virtual:" ^ name else relative_to_sail name

let position l =
  match Reporting.simp_loc l with
  | None -> nil
  | Some (p1, _) when Sail_file.handle_equal p1.pos_fname Sail_file.dummy -> nil
  | Some (p1, p2) ->
      let name = file_name p1.pos_fname in
      list
        [
          int (intern files 0 (str name) name);
          int p1.pos_lnum;
          int (p1.pos_cnum - p1.pos_bol);
          int p2.pos_lnum;
          int (p2.pos_cnum - p2.pos_bol);
        ]

let of_id (Id_aux (id, _)) =
  match id with Id s -> str s | Operator s -> list [str s] | And_bool -> int 0 | Or_bool -> int 1

let of_kid (Kid_aux (Var s, _)) = str s

let of_kind (K_aux (k, _)) = int (match k with K_type -> 0 | K_int -> 1 | K_bool -> 2)

let of_kinded_id (KOpt_aux (KOpt_kind (k, kid), _)) = list [of_kind k; of_kid kid]

let of_order (Ord_aux (o, _)) = int (match o with Ord_inc -> 0 | Ord_dec -> 1)

let of_loop = function While -> int 0 | Until -> int 1

let rec of_attribute_data (Parse_ast.Attribute_data.AD_aux (d, _)) =
  match d with
  | AD_object kvs -> tagged 0 [plist (fun (k, v) -> list [str k; of_attribute_data v]) kvs]
  | AD_list ds -> tagged 1 [plist of_attribute_data ds]
  | AD_num n -> tagged 2 [num n]
  | AD_string s -> tagged 3 [str s]
  | AD_bool b -> tagged 4 [bool b]

let of_attr (name, data) = list [str name; option of_attribute_data data]

let of_attrs = function [] -> nil | attrs -> plist of_attr attrs

let of_uannot_attrs uannot = of_attrs (List.map (fun (_, name, data) -> (name, data)) (get_attributes uannot))

let of_def_annot (da : 'a def_annot) =
  list
    [
      position da.loc;
      option
        (fun (d : Parse_ast.doc_comment) ->
          list [str d.contents; int (match d.comment_type with Comment_block -> 0 | Comment_line -> 1)]
        )
        da.doc_comment;
      of_attrs (List.map snd da.attrs);
      bool (match da.visibility with Public -> false | Private _ -> true);
    ]

let rec of_nexp (Nexp_aux (n, _)) =
  match n with
  | Nexp_id id -> tagged 0 [of_id id]
  | Nexp_var kid -> tagged 1 [of_kid kid]
  | Nexp_constant c -> tagged 2 [num c]
  | Nexp_app (f, ns) -> tagged 3 [of_id f; plist of_nexp ns]
  | Nexp_if (c, a, b) -> tagged 4 [of_nc c; of_nexp a; of_nexp b]
  | Nexp_times (a, b) -> tagged 5 [of_nexp a; of_nexp b]
  | Nexp_sum (a, b) -> tagged 6 [of_nexp a; of_nexp b]
  | Nexp_minus (a, b) -> tagged 7 [of_nexp a; of_nexp b]
  | Nexp_exp a -> tagged 8 [of_nexp a]
  | Nexp_neg a -> tagged 9 [of_nexp a]

and of_nc (NC_aux (c, _)) =
  match c with
  | NC_equal (a, b) -> tagged 0 [of_typ_arg a; of_typ_arg b]
  | NC_not_equal (a, b) -> tagged 1 [of_typ_arg a; of_typ_arg b]
  | NC_ge (a, b) -> tagged 2 [of_nexp a; of_nexp b]
  | NC_gt (a, b) -> tagged 3 [of_nexp a; of_nexp b]
  | NC_le (a, b) -> tagged 4 [of_nexp a; of_nexp b]
  | NC_lt (a, b) -> tagged 5 [of_nexp a; of_nexp b]
  | NC_set (n, cs) -> tagged 6 [of_nexp n; plist num cs]
  | NC_and (a, b) -> tagged 7 [of_nc a; of_nc b]
  | NC_or (a, b) -> tagged 8 [of_nc a; of_nc b]
  | NC_app (f, args) -> tagged 9 [of_id f; plist of_typ_arg args]
  | NC_id id -> tagged 10 [of_id id]
  | NC_var kid -> tagged 11 [of_kid kid]
  | NC_true -> int 12
  | NC_false -> int 13

and of_typ_arg (A_aux (a, _)) =
  match a with A_nexp n -> tagged 0 [of_nexp n] | A_typ t -> tagged 1 [of_typ t] | A_bool c -> tagged 2 [of_nc c]

and of_typ (Typ_aux (t, _)) =
  let v =
    match t with
    | Typ_internal_unknown -> int 0
    | Typ_id id -> tagged 1 [of_id id]
    | Typ_var kid -> tagged 2 [of_kid kid]
    | Typ_fn (args, ret) -> tagged 3 [plist of_typ args; of_typ ret]
    | Typ_bidir (a, b) -> tagged 4 [of_typ a; of_typ b]
    | Typ_tuple ts -> tagged 5 [plist of_typ ts]
    | Typ_app (id, args) -> tagged 6 [of_id id; plist of_typ_arg args]
    | Typ_exist (kids, c, t) -> tagged 7 [plist of_kinded_id kids; of_nc c; of_typ t]
  in
  int (intern types 1 v (Buffer.contents (Msgpck.StringBuf.to_string v)))

let of_quant_item (QI_aux (q, _)) =
  match q with QI_id kopt -> tagged 0 [of_kinded_id kopt] | QI_constraint c -> tagged 1 [of_nc c]

let of_typquant q = plist of_quant_item q

let of_typschm (TypSchm_aux (TypSchm_ts (q, t), _)) = list [of_typquant q; of_typ t]

let of_tannot_opt (Typ_annot_opt_aux (t, _)) =
  match t with Typ_annot_opt_none -> nil | Typ_annot_opt_some (q, t) -> list [of_typquant q; of_typ t]

let of_lit (L_aux (l, _)) =
  match l with
  | L_unit -> int 0
  | L_true -> int 1
  | L_false -> int 2
  | L_num n -> tagged 3 [num n]
  | L_hex h -> tagged 4 [str (string_of_hex_lit ~group_separator:"_" ~case:Uppercase h)]
  | L_bin b -> tagged 5 [str (string_of_bin_lit ~group_separator:"_" b)]
  | L_string s -> tagged 6 [str s]
  | L_real r ->
      let q = Util.Rational.from_rocq r in
      tagged 7 [num (Q.num q); num (Q.den q)]

let of_bits bs = str (String.concat "" (List.map (function Bit.B0 -> "0" | Bit.B1 -> "1") bs))

let rec of_value = function
  | V_bitvector bs -> tagged 0 [of_bits bs]
  | V_vector vs -> tagged 1 [plist of_value vs]
  | V_list vs -> tagged 2 [plist of_value vs]
  | V_int n -> tagged 3 [num n]
  | V_real r ->
      let q = Util.Rational.from_rocq r in
      tagged 4 [num (Q.num q); num (Q.den q)]
  | V_bool b -> tagged 5 [bool b]
  | V_tuple vs -> tagged 6 [plist of_value vs]
  | V_unit -> int 7
  | V_string s -> tagged 8 [str s]
  | V_ref id -> tagged 9 [of_id id]
  | V_member id -> tagged 10 [of_id id]
  | V_ctor (id, vs) -> tagged 11 [of_id id; plist of_value vs]
  | V_record fs -> tagged 12 [plist (fun (id, v) -> list [of_id id; of_value v]) fs]

let rec of_typ_pat (TP_aux (tp, _)) =
  match tp with
  | TP_wild -> int 0
  | TP_var kid -> tagged 1 [of_kid kid]
  | TP_app (id, tps) -> tagged 2 [of_id id; plist of_typ_pat tps]

let of_struct_name = function SN_anon -> nil | SN_id id -> of_id id

let annot_fields (l, tannot) =
  let pos = position l in
  let typ = match Type_check.destruct_tannot tannot with Some (_, t) -> of_typ t | None -> nil in
  let attrs = of_uannot_attrs (Type_check.untyped_annot tannot) in
  let inst =
    let bindings = Option.fold ~none:[] ~some:KBindings.bindings (Type_check.get_instantiations tannot) in
    match List.filter_map (fun (kid, A_aux (a, _)) -> match a with A_typ t -> Some (kid, t) | _ -> None) bindings with
    | [] -> nil
    | inst -> plist (fun (kid, t) -> list [of_kid kid; of_typ t]) inst
  in
  (pos, typ, attrs, inst)

let of_annot annot =
  let pos, typ, attrs, inst = annot_fields annot in
  list [pos; typ; attrs; inst]

let annotated of_desc desc annot =
  let pos, typ, attrs, inst = annot_fields annot in
  list [pos; of_desc desc; typ; attrs; inst]

let rec of_pat (P_aux (p, annot)) = annotated of_pat_desc p annot

and of_pat_desc = function
  | P_lit l -> tagged 0 [of_lit l]
  | P_wild -> int 1
  | P_or (a, b) -> tagged 2 [of_pat a; of_pat b]
  | P_not p -> tagged 3 [of_pat p]
  | P_as (p, id) -> tagged 4 [of_pat p; of_id id]
  | P_typ (t, p) -> tagged 5 [of_typ t; of_pat p]
  | P_id id -> tagged 6 [of_id id]
  | P_var (p, tp) -> tagged 7 [of_pat p; of_typ_pat tp]
  | P_app (id, ps) -> tagged 8 [of_id id; plist of_pat ps]
  | P_vector ps -> tagged 9 [plist of_pat ps]
  | P_vector_concat ps -> tagged 10 [plist of_pat ps]
  | P_vector_subrange (id, a, b) -> tagged 11 [of_id id; num a; num b]
  | P_tuple ps -> tagged 12 [plist of_pat ps]
  | P_list ps -> tagged 13 [plist of_pat ps]
  | P_cons (a, b) -> tagged 14 [of_pat a; of_pat b]
  | P_string_append ps -> tagged 15 [plist of_pat ps]
  | P_struct (sn, fps, wild) ->
      tagged 16
        [
          of_struct_name sn;
          plist (fun (id, p) -> list [of_id id; of_pat p]) fps;
          bool (match wild with FP_wild _ -> true | FP_no_wild -> false);
        ]

let rec of_mpat (MP_aux (p, annot)) = annotated of_mpat_desc p annot

and of_mpat_desc = function
  | MP_lit l -> tagged 0 [of_lit l]
  | MP_id id -> tagged 1 [of_id id]
  | MP_app (id, ps) -> tagged 2 [of_id id; plist of_mpat ps]
  | MP_vector ps -> tagged 3 [plist of_mpat ps]
  | MP_vector_concat ps -> tagged 4 [plist of_mpat ps]
  | MP_vector_subrange (id, a, b) -> tagged 5 [of_id id; num a; num b]
  | MP_tuple ps -> tagged 6 [plist of_mpat ps]
  | MP_list ps -> tagged 7 [plist of_mpat ps]
  | MP_cons (a, b) -> tagged 8 [of_mpat a; of_mpat b]
  | MP_string_append ps -> tagged 9 [plist of_mpat ps]
  | MP_typ (p, t) -> tagged 10 [of_mpat p; of_typ t]
  | MP_as (p, id) -> tagged 11 [of_mpat p; of_id id]
  | MP_struct (sn, fps) -> tagged 12 [of_struct_name sn; plist (fun (id, p) -> list [of_id id; of_mpat p]) fps]

let is_match (E_aux (e, _)) = match e with E_match _ -> true | _ -> false

let last_body (Pat_aux (p, _)) = match p with Pat_exp (_, body) | Pat_when (_, _, body) -> body

let rec of_exp (E_aux (e, annot)) = annotated of_exp_desc e annot

and of_exp_desc = function
  | E_block es -> tagged 0 [plist of_exp es]
  | E_id id -> tagged 1 [of_id id]
  | E_lit l -> tagged 2 [of_lit l]
  | E_typ (t, e) -> tagged 3 [of_typ t; of_exp e]
  | E_app (f, es) -> tagged 4 [of_id f; plist of_exp es]
  | E_tuple es -> tagged 5 [plist of_exp es]
  | E_if (c, t, e) -> tagged 6 [of_exp c; of_exp t; of_exp e]
  | E_loop (loop, Measure_aux (m, _), c, body) ->
      let m = match m with Measure_none -> nil | Measure_some e -> of_exp e in
      tagged 7 [of_loop loop; m; of_exp c; of_exp body]
  | E_for (id, a, b, step, ord, body) -> tagged 8 [of_id id; of_exp a; of_exp b; of_exp step; of_order ord; of_exp body]
  | E_vector es -> tagged 9 [plist of_exp es]
  | E_vector_append (a, b) -> tagged 10 [of_exp a; of_exp b]
  | E_list es -> tagged 11 [plist of_exp es]
  | E_cons (a, b) -> tagged 12 [of_exp a; of_exp b]
  | E_struct (sn, fs) -> tagged 13 [of_struct_name sn; plist of_fexp fs]
  | E_struct_update (e, fs) -> tagged 14 [of_exp e; plist of_fexp fs]
  | E_field (e, id) -> tagged 15 [of_exp e; of_id id]
  | E_match (e, arms) when arms <> [] && is_match (last_body (List.nth arms (List.length arms - 1))) ->
      of_match_chain e arms
  | E_match (e, arms) -> tagged 16 [of_exp e; plist of_pexp arms]
  | E_let (p, a, b) -> tagged 17 [of_pat p; of_exp a; of_exp b]
  | E_assign (le, e) -> tagged 18 [of_lexp le; of_exp e]
  | E_sizeof n -> tagged 19 [of_nexp n]
  | E_return e -> tagged 20 [of_exp e]
  | E_exit e -> tagged 21 [of_exp e]
  | E_config keys -> tagged 22 [plist str keys]
  | E_ref id -> tagged 23 [of_id id]
  | E_throw e -> tagged 24 [of_exp e]
  | E_try (e, arms) -> tagged 25 [of_exp e; plist of_pexp arms]
  | E_assert (a, b) -> tagged 26 [of_exp a; of_exp b]
  | E_var (le, a, b) -> tagged 27 [of_lexp le; of_exp a; of_exp b]
  | E_undef -> int 28
  | E_internal_plet (p, a, b) -> tagged 29 [of_pat p; of_exp a; of_exp b]
  | E_internal_return e -> tagged 30 [of_exp e]
  | E_internal_value v -> tagged 31 [of_value v]
  | E_internal_assume (c, e) -> tagged 32 [of_nc c; of_exp e]
  | E_constraint c -> tagged 33 [of_nc c]

and of_arms arms =
  let n = List.length arms in
  plist (fun x -> x) (List.mapi (fun i arm -> if i = n - 1 then of_pexp ~body:false arm else of_pexp arm) arms)

and of_match_chain e arms =
  let head_scrutinee = of_exp e in
  let head_arms = of_arms arms in
  let rec links acc body =
    match body with
    | E_aux (E_match (e, arms), annot) when arms <> [] && is_match (last_body (List.nth arms (List.length arms - 1)))
      ->
        let annot = of_annot annot in
        let scrutinee = of_exp e in
        let arms_v = of_arms arms in
        links (list [annot; scrutinee; arms_v] :: acc) (last_body (List.nth arms (List.length arms - 1)))
    | _ -> (List.rev acc, body)
  in
  let chain, final = links [] (last_body (List.nth arms (List.length arms - 1))) in
  tagged 34 [head_scrutinee; head_arms; list chain; of_exp final]

and of_fexp (FE_aux (FE_fexp (id, e), annot)) =
  let annot = of_annot annot in
  list [annot; of_id id; of_exp e]

and of_pexp ?(body = true) (Pat_aux (p, annot)) =
  let annot = of_annot annot in
  match p with
  | Pat_exp (p, e) ->
      let p = of_pat p in
      list [annot; p; nil; (if body then of_exp e else nil)]
  | Pat_when (p, g, e) ->
      let p = of_pat p in
      let g = of_exp g in
      list [annot; p; g; (if body then of_exp e else nil)]

and of_lexp (LE_aux (le, annot)) = annotated of_lexp_desc le annot

and of_lexp_desc = function
  | LE_id id -> tagged 0 [of_id id]
  | LE_deref e -> tagged 1 [of_exp e]
  | LE_typ (t, id) -> tagged 2 [of_typ t; of_id id]
  | LE_tuple les -> tagged 3 [plist of_lexp les]
  | LE_vector_concat les -> tagged 4 [plist of_lexp les]
  | LE_vector (le, e) -> tagged 5 [of_lexp le; of_exp e]
  | LE_vector_range (le, a, b) -> tagged 6 [of_lexp le; of_exp a; of_exp b]
  | LE_field (le, id) -> tagged 7 [of_lexp le; of_id id]

let of_mpexp (MPat_aux (p, annot)) =
  let annot = of_annot annot in
  match p with
  | MPat_pat p -> list [annot; of_mpat p; nil]
  | MPat_when (p, g) ->
      let p = of_mpat p in
      list [annot; p; of_exp g]

let of_funcl (FCL_aux (FCL_funcl (id, pexp), (da, tannot))) =
  let annot = of_annot (da.loc, tannot) in
  list [of_def_annot da; annot; of_id id; of_pexp pexp]

let of_mapcl (MCL_aux (cl, (da, tannot))) =
  let desc =
    match cl with
    | MCL_bidir (a, b) -> tagged 0 [of_mpexp a; of_mpexp b]
    | MCL_forwards p -> tagged 1 [of_pexp p]
    | MCL_backwards p -> tagged 2 [of_pexp p]
  in
  list [of_def_annot da; of_annot (da.loc, tannot); desc]

let of_rec_opt (Rec_aux (r, _)) =
  match r with Rec_nonrec -> int 0 | Rec_rec -> int 1 | Rec_measure (p, e) -> tagged 2 [of_pat p; of_exp e]

let of_fundef (FD_aux (FD_function (r, t, funcls), annot)) =
  let annot = of_annot annot in
  list [annot; of_rec_opt r; of_tannot_opt t; plist of_funcl funcls]

let of_type_union (Tu_aux (Tu_ty_id (t, id), da)) = list [of_def_annot da; of_typ t; of_id id]

let rec of_index_range (BF_aux (ir, _)) =
  match ir with
  | BF_single n -> tagged 0 [of_nexp n]
  | BF_range (a, b) -> tagged 1 [of_nexp a; of_nexp b]
  | BF_concat (a, b) -> tagged 2 [of_index_range a; of_index_range b]

let of_record_field ((id, t), da) = list [of_def_annot da; of_id id; of_typ t]

let rec of_type_def (TD_aux (td, annot)) =
  let annot = of_annot annot in
  list [annot; of_type_def_desc td]

and of_type_def_desc = function
  | TD_abbrev (id, q, arg) -> tagged 0 [of_id id; of_typquant q; of_typ_arg arg]
  | TD_record (id, q, fields, b) -> tagged 1 [of_id id; of_typquant q; plist of_record_field fields; bool b]
  | TD_variant (id, q, tus, b) -> tagged 2 [of_id id; of_typquant q; plist of_type_union tus; bool b]
  | TD_enum (id, members, b) ->
      tagged 3 [of_id id; plist (fun (id, da) -> list [of_def_annot da; of_id id]) members; bool b]
  | TD_abstract (id, k, key) -> tagged 4 [of_id id; of_kind k; option (plist str) key]
  | TD_bitfield (id, t, fields) ->
      tagged 5 [of_id id; of_typ t; plist (fun ((id, ir), da) -> list [of_def_annot da; of_id id; of_index_range ir]) fields]

let of_val_spec (VS_aux (VS_val_spec (ts, id, ext), annot)) =
  let annot = of_annot annot in
  list
    [
      annot;
      of_typschm ts;
      of_id id;
      option
        (fun (e : extern) -> list [bool e.pure; plist (fun (target, name) -> list [str target; str name]) e.bindings])
        ext;
    ]

let rec of_scattered (SD_aux (sd, annot)) =
  let annot = of_annot annot in
  list [annot; of_scattered_desc sd]

and of_scattered_desc = function
  | SD_function (id, t) -> tagged 0 [of_id id; of_tannot_opt t]
  | SD_funcl funcl -> tagged 1 [of_funcl funcl]
  | SD_variant (id, q) -> tagged 2 [of_id id; of_typquant q]
  | SD_unioncl (id, tu) -> tagged 3 [of_id id; of_type_union tu]
  | SD_internal_unioncl_record (id, rid, q, fields) ->
      tagged 4 [of_id id; of_id rid; of_typquant q; plist of_record_field fields]
  | SD_mapping (id, t) -> tagged 5 [of_id id; of_tannot_opt t]
  | SD_mapcl (id, mapcl) -> tagged 6 [of_id id; of_mapcl mapcl]
  | SD_enum id -> tagged 7 [of_id id]
  | SD_enumcl (id, member) -> tagged 8 [of_id id; of_id member]
  | SD_end id -> tagged 9 [of_id id]

let of_subst (IS_aux (s, _)) =
  match s with IS_typ (kid, arg) -> tagged 0 [of_kid kid; of_typ_arg arg] | IS_id (a, b) -> tagged 1 [of_id a; of_id b]

let of_pragma = function
  | Pragma_line (s, _) -> tagged 0 [str (relative_to_sail s)]
  | Pragma_structured kvs -> tagged 1 [plist (fun (k, v) -> list [str k; of_attribute_data v]) kvs]

let rec of_def (DEF_aux (d, da)) =
  let da = of_def_annot da in
  let desc =
    match d with
    | DEF_type td -> tagged 0 [of_type_def td]
    | DEF_constraint c -> tagged 1 [of_nc c]
    | DEF_fundef fd -> tagged 2 [of_fundef fd]
    | DEF_mapdef (MD_aux (MD_mapping (id, t, mapcls), annot)) ->
        let annot = of_annot annot in
        tagged 3 [annot; of_id id; of_tannot_opt t; plist of_mapcl mapcls]
    | DEF_impl funcl -> tagged 4 [of_funcl funcl]
    | DEF_let (p, e) -> tagged 5 [of_pat p; of_exp e]
    | DEF_val vs -> tagged 6 [of_val_spec vs]
    | DEF_outcome (OV_aux (OV_outcome (id, ts, q), _), defs) ->
        tagged 7 [of_id id; of_typschm ts; of_typquant q; plist of_def defs]
    | DEF_instantiation (IN_aux (IN_id id, annot), substs) ->
        let annot = of_annot annot in
        tagged 8 [annot; of_id id; plist of_subst substs]
    | DEF_fixity (prec, n, id) -> tagged 9 [int (match prec with Infix -> 0 | InfixL -> 1 | InfixR -> 2); num n; of_id id]
    | DEF_overload (id, ids) -> tagged 10 [of_id id; plist of_id ids]
    | DEF_default (DT_aux (DT_order o, _)) -> tagged 11 [of_order o]
    | DEF_scattered sd -> tagged 12 [of_scattered sd]
    | DEF_measure (id, p, e) -> tagged 13 [of_id id; of_pat p; of_exp e]
    | DEF_loop_measures (id, measures) ->
        let typed e = map_exp_annot (fun (l, ()) -> (l, Type_check.empty_tannot)) e in
        tagged 14 [of_id id; plist (fun (loop, e) -> list [of_loop loop; of_exp (typed e)]) measures]
    | DEF_register (DEC_aux (DEC_reg (t, id, e), annot)) ->
        let annot = of_annot annot in
        tagged 15 [annot; of_typ t; of_id id; option of_exp e]
    | DEF_internal_mutrec fds -> tagged 16 [plist of_fundef fds]
    | DEF_pragma (name, p) -> tagged 17 [str name; of_pragma p]
  in
  list [da; desc]

let rec strip_trailing_slashes dir =
  let n = String.length dir in
  if n > 1 && dir.[n - 1] = '/' then strip_trailing_slashes (String.sub dir 0 (n - 1)) else dir

let emit_ast ~sail_dir:dir oc (ast : Type_check.typed_ast) =
  sail_dir := strip_trailing_slashes dir;
  Hashtbl.reset files;
  Hashtbl.reset types;
  pending := [];
  let buf = Buffer.create 4096 in
  let write v =
    let _ = Msgpck.StringBuf.write buf v in
    Buffer.output_buffer oc buf;
    Buffer.clear buf
  in
  write (list [str "sail-ast"; int version; str (Version.to_string Version.current)]);
  List.iter
    (fun d ->
      let v = of_def d in
      List.iter write (List.rev !pending);
      pending := [];
      write (list [int 2; v])
    )
    ast.defs
