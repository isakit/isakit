(* The dump of a typed Sail AST in the text format that the C++ printer of
   isakit writes, which is specified in include/isakit/Sail/Printer.h. The dump
   is written from the AST that the type checker produced, so that comparing
   it with the output of the C++ printer tests the encoder and the C++ reader
   together. File names follow the rules of [Encode]. *)

open Libsail
open Ast
open Ast_defs
open Ast_util
open Ast_compare

let b = Buffer.create (1 lsl 20)
let add = Buffer.add_string b
let char = Buffer.add_char b

let list f xs =
  char '[';
  List.iteri
    (fun i x ->
      if i > 0 then char ' ';
      f x
    )
    xs;
  char ']'

let string s =
  char '"';
  String.iter
    (fun c ->
      match c with
      | '\\' -> add "\\\\"
      | '"' -> add "\\\""
      | '\n' -> add "\\n"
      | '\t' -> add "\\t"
      | c when Char.code c < 0x20 || Char.code c >= 0x7f -> add (Printf.sprintf "\\x%02x" (Char.code c))
      | c -> char c
    )
    s;
  char '"'

let num n = add (Nat_big_num.to_string n)
let bool v = add (if v then "true" else "false")

let id (Id_aux (i, _)) =
  match i with
  | Id s -> add s
  | Operator s ->
      add "(operator ";
      string s;
      char ')'
  | And_bool -> add "(and_bool)"
  | Or_bool -> add "(or_bool)"

let kid (Kid_aux (Var s, _)) = add s

let kind_name (K_aux (k, _)) = match k with K_type -> "Type" | K_int -> "Int" | K_bool -> "Bool"

let kinded_id (KOpt_aux (KOpt_kind (k, v), _)) =
  char '(';
  add (kind_name k);
  char ' ';
  kid v;
  char ')'

let location l =
  match Reporting.simp_loc l with
  | None -> false
  | Some (p1, _) when Sail_file.handle_equal p1.pos_fname Sail_file.dummy -> false
  | Some (p1, p2) ->
      string (Encode.file_name p1.pos_fname);
      add (Printf.sprintf ":%d:%d-%d:%d" p1.pos_lnum (p1.pos_cnum - p1.pos_bol) p2.pos_lnum (p2.pos_cnum - p2.pos_bol));
      true

let rec attr_data (Parse_ast.Attribute_data.AD_aux (d, _)) =
  match d with
  | AD_object kvs ->
      add "(object ";
      list
        (fun (k, v) ->
          char '(';
          string k;
          char ' ';
          attr_data v;
          char ')'
        )
        kvs;
      char ')'
  | AD_list ds ->
      add "(list ";
      list attr_data ds;
      char ')'
  | AD_num n -> num n
  | AD_string s -> string s
  | AD_bool v -> bool v

let attrs attributes =
  char '$';
  list
    (fun (name, data) ->
      char '(';
      string name;
      char ' ';
      (match data with Some d -> attr_data d | None -> char '_');
      char ')'
    )
    attributes

let rec nexp (Nexp_aux (n, _)) =
  let binary op a c =
    char '(';
    add op;
    char ' ';
    nexp a;
    char ' ';
    nexp c;
    char ')'
  in
  match n with
  | Nexp_id i ->
      add "(id ";
      id i;
      char ')'
  | Nexp_var v -> kid v
  | Nexp_constant c -> num c
  | Nexp_app (f, ns) ->
      add "(app ";
      id f;
      char ' ';
      list nexp ns;
      char ')'
  | Nexp_if (c, x, y) ->
      add "(if ";
      constraint_ c;
      char ' ';
      nexp x;
      char ' ';
      nexp y;
      char ')'
  | Nexp_times (x, y) -> binary "*" x y
  | Nexp_sum (x, y) -> binary "+" x y
  | Nexp_minus (x, y) -> binary "-" x y
  | Nexp_exp x ->
      add "(2^ ";
      nexp x;
      char ')'
  | Nexp_neg x ->
      add "(neg ";
      nexp x;
      char ')'

and constraint_ (NC_aux (c, _)) =
  let args op x y =
    char '(';
    add op;
    char ' ';
    typ_arg x;
    char ' ';
    typ_arg y;
    char ')'
  in
  let nexps op x y =
    char '(';
    add op;
    char ' ';
    nexp x;
    char ' ';
    nexp y;
    char ')'
  in
  let constraints op x y =
    char '(';
    add op;
    char ' ';
    constraint_ x;
    char ' ';
    constraint_ y;
    char ')'
  in
  match c with
  | NC_equal (x, y) -> args "==" x y
  | NC_not_equal (x, y) -> args "!=" x y
  | NC_ge (x, y) -> nexps ">=" x y
  | NC_gt (x, y) -> nexps ">" x y
  | NC_le (x, y) -> nexps "<=" x y
  | NC_lt (x, y) -> nexps "<" x y
  | NC_set (n, values) ->
      add "(in ";
      nexp n;
      char ' ';
      list num values;
      char ')'
  | NC_and (x, y) -> constraints "&" x y
  | NC_or (x, y) -> constraints "|" x y
  | NC_app (f, targs) ->
      add "(app ";
      id f;
      char ' ';
      list typ_arg targs;
      char ')'
  | NC_id i ->
      add "(id ";
      id i;
      char ')'
  | NC_var v -> kid v
  | NC_true -> add "true"
  | NC_false -> add "false"

and typ_arg (A_aux (a, _)) =
  match a with
  | A_nexp n ->
      add "(nexp ";
      nexp n;
      char ')'
  | A_typ t ->
      add "(type ";
      typ t;
      char ')'
  | A_bool c ->
      add "(bool ";
      constraint_ c;
      char ')'

and typ (Typ_aux (t, _)) =
  match t with
  | Typ_internal_unknown -> char '?'
  | Typ_id i -> id i
  | Typ_var v -> kid v
  | Typ_fn (args, ret) ->
      add "(fn ";
      list typ args;
      char ' ';
      typ ret;
      char ')'
  | Typ_bidir (x, y) ->
      add "(bidir ";
      typ x;
      char ' ';
      typ y;
      char ')'
  | Typ_tuple ts ->
      add "(tuple ";
      list typ ts;
      char ')'
  | Typ_app (i, targs) ->
      add "(app ";
      id i;
      char ' ';
      list typ_arg targs;
      char ')'
  | Typ_exist (vars, c, t) ->
      add "(exist ";
      list kinded_id vars;
      char ' ';
      constraint_ c;
      char ' ';
      typ t;
      char ')'

(* Writes the annotation of a node, each part preceded by a space. *)
let annot (l, tannot) =
  let start = Buffer.length b in
  add " @";
  if not (location l) then Buffer.truncate b start;
  ( match Type_check.destruct_tannot tannot with
  | Some (_, t) ->
      add " :";
      typ t
  | None -> ()
  );
  ( match get_attributes (Type_check.untyped_annot tannot) with
  | [] -> ()
  | attributes ->
      char ' ';
      attrs (List.map (fun (_, name, data) -> (name, data)) attributes)
  );
  let inst =
    match Type_check.get_instantiations tannot with
    | None -> []
    | Some inst -> KBindings.fold (fun v (A_aux (a, _)) acc -> match a with A_typ t -> (v, t) :: acc | _ -> acc) inst []
  in
  match List.rev inst with
  | [] -> ()
  | inst ->
      add " !";
      list
        (fun (v, t) ->
          char '(';
          kid v;
          char ' ';
          typ t;
          char ')'
        )
        inst

let def_annot (da : 'a def_annot) =
  char '{';
  let first = ref true in
  let separate () = if !first then first := false else char ' ' in
  let start = Buffer.length b in
  char '@';
  if location da.loc then first := false else Buffer.truncate b start;
  Option.iter
    (fun (d : Parse_ast.doc_comment) ->
      separate ();
      add (match d.comment_type with Comment_block -> "doc block " | Comment_line -> "doc line ");
      string d.contents
    )
    da.doc_comment;
  ( match da.attrs with
  | [] -> ()
  | attributes ->
      separate ();
      attrs (List.map snd attributes)
  );
  ( match da.visibility with
  | Private _ ->
      separate ();
      add "private"
  | Public -> ()
  );
  char '}'

let quant q =
  list
    (function
      | QI_aux (QI_id v, _) -> kinded_id v
      | QI_aux (QI_constraint c, _) ->
          add "(constraint ";
          constraint_ c;
          char ')'
      )
    q

let scheme (TypSchm_aux (TypSchm_ts (q, t), _)) =
  add "(scheme ";
  quant q;
  char ' ';
  typ t;
  char ')'

let type_annot (Typ_annot_opt_aux (t, _)) =
  match t with
  | Typ_annot_opt_none -> char '_'
  | Typ_annot_opt_some (q, t) ->
      add "(scheme ";
      quant q;
      char ' ';
      typ t;
      char ')'

let rational r =
  let q = Util.Rational.from_rocq r in
  num (Q.num q);
  char ' ';
  num (Q.den q)

let lit (L_aux (l, _)) =
  match l with
  | L_unit -> add "L_unit"
  | L_true -> add "L_true"
  | L_false -> add "L_false"
  | L_num n ->
      add "(L_num ";
      num n;
      char ')'
  | L_hex h ->
      add "(L_hex ";
      string (string_of_hex_lit ~group_separator:"_" ~case:Uppercase h);
      char ')'
  | L_bin bits ->
      add "(L_bin ";
      string (string_of_bin_lit ~group_separator:"_" bits);
      char ')'
  | L_string s ->
      add "(L_string ";
      string s;
      char ')'
  | L_real r ->
      add "(L_real ";
      rational r;
      char ')'

let rec value v =
  let values name vs =
    char '(';
    add name;
    char ' ';
    list value vs;
    char ')'
  in
  match v with
  | V_bitvector bits ->
      add "(V_bitvector ";
      string (String.concat "" (List.map (function Bit.B0 -> "0" | Bit.B1 -> "1") bits));
      char ')'
  | V_vector vs -> values "V_vector" vs
  | V_list vs -> values "V_list" vs
  | V_int n ->
      add "(V_int ";
      num n;
      char ')'
  | V_real r ->
      add "(V_real ";
      rational r;
      char ')'
  | V_bool v ->
      add "(V_bool ";
      bool v;
      char ')'
  | V_tuple vs -> values "V_tuple" vs
  | V_unit -> add "V_unit"
  | V_string s ->
      add "(V_string ";
      string s;
      char ')'
  | V_ref i ->
      add "(V_ref ";
      id i;
      char ')'
  | V_member i ->
      add "(V_member ";
      id i;
      char ')'
  | V_ctor (i, vs) ->
      add "(V_ctor ";
      id i;
      char ' ';
      list value vs;
      char ')'
  | V_record fs ->
      add "(V_record ";
      list
        (fun (i, v) ->
          char '(';
          id i;
          char ' ';
          value v;
          char ')'
        )
        fs;
      char ')'

let rec typ_pat (TP_aux (tp, _)) =
  match tp with
  | TP_wild -> add "TP_wild"
  | TP_var v ->
      add "(TP_var ";
      kid v;
      char ')'
  | TP_app (i, tps) ->
      add "(TP_app ";
      id i;
      char ' ';
      list typ_pat tps;
      char ')'

let struct_name = function SN_anon -> char '_' | SN_id i -> id i

(* Writes a node as its constructor, its fields, and its annotation. *)
let node name fields a =
  char '(';
  add name;
  fields ();
  annot a;
  char ')'

let sp f x =
  char ' ';
  f x

let rec pat (P_aux (p, a)) =
  let pats name ps = node name (fun () -> sp (list pat) ps) a in
  match p with
  | P_lit l -> node "P_lit" (fun () -> sp lit l) a
  | P_wild -> node "P_wild" ignore a
  | P_or (x, y) ->
      node "P_or"
        (fun () ->
          sp pat x;
          sp pat y
        )
        a
  | P_not x -> node "P_not" (fun () -> sp pat x) a
  | P_as (x, i) ->
      node "P_as"
        (fun () ->
          sp pat x;
          sp id i
        )
        a
  | P_typ (t, x) ->
      node "P_typ"
        (fun () ->
          sp typ t;
          sp pat x
        )
        a
  | P_id i -> node "P_id" (fun () -> sp id i) a
  | P_var (x, tp) ->
      node "P_var"
        (fun () ->
          sp pat x;
          sp typ_pat tp
        )
        a
  | P_app (i, ps) ->
      node "P_app"
        (fun () ->
          sp id i;
          sp (list pat) ps
        )
        a
  | P_vector ps -> pats "P_vector" ps
  | P_vector_concat ps -> pats "P_vector_concat" ps
  | P_vector_subrange (i, hi, lo) ->
      node "P_vector_subrange"
        (fun () ->
          sp id i;
          sp num hi;
          sp num lo
        )
        a
  | P_tuple ps -> pats "P_tuple" ps
  | P_list ps -> pats "P_list" ps
  | P_cons (x, y) ->
      node "P_cons"
        (fun () ->
          sp pat x;
          sp pat y
        )
        a
  | P_string_append ps -> pats "P_string_append" ps
  | P_struct (sn, fps, wild) ->
      node "P_struct"
        (fun () ->
          sp struct_name sn;
          sp
            (list (fun (f, x) ->
                 char '(';
                 id f;
                 sp pat x;
                 char ')'
             )
            )
            fps;
          sp bool (match wild with FP_wild _ -> true | FP_no_wild -> false)
        )
        a

let rec mpat (MP_aux (p, a)) =
  let pats name ps = node name (fun () -> sp (list mpat) ps) a in
  match p with
  | MP_lit l -> node "MP_lit" (fun () -> sp lit l) a
  | MP_id i -> node "MP_id" (fun () -> sp id i) a
  | MP_app (i, ps) ->
      node "MP_app"
        (fun () ->
          sp id i;
          sp (list mpat) ps
        )
        a
  | MP_vector ps -> pats "MP_vector" ps
  | MP_vector_concat ps -> pats "MP_vector_concat" ps
  | MP_vector_subrange (i, hi, lo) ->
      node "MP_vector_subrange"
        (fun () ->
          sp id i;
          sp num hi;
          sp num lo
        )
        a
  | MP_tuple ps -> pats "MP_tuple" ps
  | MP_list ps -> pats "MP_list" ps
  | MP_cons (x, y) ->
      node "MP_cons"
        (fun () ->
          sp mpat x;
          sp mpat y
        )
        a
  | MP_string_append ps -> pats "MP_string_append" ps
  | MP_typ (x, t) ->
      node "MP_typ"
        (fun () ->
          sp mpat x;
          sp typ t
        )
        a
  | MP_as (x, i) ->
      node "MP_as"
        (fun () ->
          sp mpat x;
          sp id i
        )
        a
  | MP_struct (sn, fps) ->
      node "MP_struct"
        (fun () ->
          sp struct_name sn;
          sp
            (list (fun (f, x) ->
                 char '(';
                 id f;
                 sp mpat x;
                 char ')'
             )
            )
            fps
        )
        a

let rec exp (E_aux (e, a)) =
  let exps name es = node name (fun () -> sp (list exp) es) a in
  let fields name xs = node name (fun () -> List.iter (sp exp) xs) a in
  match e with
  | E_block es -> exps "E_block" es
  | E_id i -> node "E_id" (fun () -> sp id i) a
  | E_lit l -> node "E_lit" (fun () -> sp lit l) a
  | E_typ (t, x) ->
      node "E_typ"
        (fun () ->
          sp typ t;
          sp exp x
        )
        a
  | E_app (f, es) ->
      node "E_app"
        (fun () ->
          sp id f;
          sp (list exp) es
        )
        a
  | E_tuple es -> exps "E_tuple" es
  | E_if (c, t, f) -> fields "E_if" [c; t; f]
  | E_loop (loop, Measure_aux (m, _), c, body) ->
      node "E_loop"
        (fun () ->
          add (match loop with While -> " while " | Until -> " until ");
          (match m with Measure_none -> char '_' | Measure_some m -> exp m);
          sp exp c;
          sp exp body
        )
        a
  | E_for (v, from, upto, step, ord, body) ->
      node "E_for"
        (fun () ->
          sp id v;
          sp exp from;
          sp exp upto;
          sp exp step;
          add (match ord with Ord_aux (Ord_inc, _) -> " inc" | Ord_aux (Ord_dec, _) -> " dec");
          sp exp body
        )
        a
  | E_vector es -> exps "E_vector" es
  | E_vector_append (x, y) -> fields "E_vector_append" [x; y]
  | E_list es -> exps "E_list" es
  | E_cons (x, y) -> fields "E_cons" [x; y]
  | E_struct (sn, fs) ->
      node "E_struct"
        (fun () ->
          sp struct_name sn;
          sp (list fexp) fs
        )
        a
  | E_struct_update (x, fs) ->
      node "E_struct_update"
        (fun () ->
          sp exp x;
          sp (list fexp) fs
        )
        a
  | E_field (x, f) ->
      node "E_field"
        (fun () ->
          sp exp x;
          sp id f
        )
        a
  | E_match (x, arms) ->
      node "E_match"
        (fun () ->
          sp exp x;
          sp (list pexp) arms
        )
        a
  | E_let (p, x, y) ->
      node "E_let"
        (fun () ->
          sp pat p;
          sp exp x;
          sp exp y
        )
        a
  | E_assign (le, x) ->
      node "E_assign"
        (fun () ->
          sp lexp le;
          sp exp x
        )
        a
  | E_sizeof n -> node "E_sizeof" (fun () -> sp nexp n) a
  | E_return x -> fields "E_return" [x]
  | E_exit x -> fields "E_exit" [x]
  | E_config keys -> node "E_config" (fun () -> sp (list string) keys) a
  | E_ref i -> node "E_ref" (fun () -> sp id i) a
  | E_throw x -> fields "E_throw" [x]
  | E_try (x, arms) ->
      node "E_try"
        (fun () ->
          sp exp x;
          sp (list pexp) arms
        )
        a
  | E_assert (x, y) -> fields "E_assert" [x; y]
  | E_var (le, x, y) ->
      node "E_var"
        (fun () ->
          sp lexp le;
          sp exp x;
          sp exp y
        )
        a
  | E_undef -> node "E_undef" ignore a
  | E_internal_plet (p, x, y) ->
      node "E_internal_plet"
        (fun () ->
          sp pat p;
          sp exp x;
          sp exp y
        )
        a
  | E_internal_return x -> fields "E_internal_return" [x]
  | E_internal_value v -> node "E_internal_value" (fun () -> sp value v) a
  | E_internal_assume (c, x) ->
      node "E_internal_assume"
        (fun () ->
          sp constraint_ c;
          sp exp x
        )
        a
  | E_constraint c -> node "E_constraint" (fun () -> sp constraint_ c) a

and fexp (FE_aux (FE_fexp (f, x), a)) =
  node "FE_fexp"
    (fun () ->
      sp id f;
      sp exp x
    )
    a

and pexp (Pat_aux (p, a)) =
  match p with
  | Pat_exp (x, body) ->
      node "Pat_exp"
        (fun () ->
          sp pat x;
          sp exp body
        )
        a
  | Pat_when (x, g, body) ->
      node "Pat_when"
        (fun () ->
          sp pat x;
          sp exp g;
          sp exp body
        )
        a

and lexp (LE_aux (le, a)) =
  let lexps name ls = node name (fun () -> sp (list lexp) ls) a in
  match le with
  | LE_id i -> node "LE_id" (fun () -> sp id i) a
  | LE_deref x -> node "LE_deref" (fun () -> sp exp x) a
  | LE_typ (t, i) ->
      node "LE_typ"
        (fun () ->
          sp typ t;
          sp id i
        )
        a
  | LE_tuple ls -> lexps "LE_tuple" ls
  | LE_vector_concat ls -> lexps "LE_vector_concat" ls
  | LE_vector (l, x) ->
      node "LE_vector"
        (fun () ->
          sp lexp l;
          sp exp x
        )
        a
  | LE_vector_range (l, x, y) ->
      node "LE_vector_range"
        (fun () ->
          sp lexp l;
          sp exp x;
          sp exp y
        )
        a
  | LE_field (l, f) ->
      node "LE_field"
        (fun () ->
          sp lexp l;
          sp id f
        )
        a

let mpexp (MPat_aux (p, a)) =
  match p with
  | MPat_pat x -> node "MPat_pat" (fun () -> sp mpat x) a
  | MPat_when (x, g) ->
      node "MPat_when"
        (fun () ->
          sp mpat x;
          sp exp g
        )
        a

let funcl (FCL_aux (FCL_funcl (f, p), (da, tannot))) =
  node "FCL_funcl"
    (fun () ->
      sp def_annot da;
      sp id f;
      sp pexp p
    )
    (da.loc, tannot)

let mapcl (MCL_aux (cl, (da, tannot))) =
  match cl with
  | MCL_bidir (x, y) ->
      node "MCL_bidir"
        (fun () ->
          sp def_annot da;
          sp mpexp x;
          sp mpexp y
        )
        (da.loc, tannot)
  | MCL_forwards p ->
      node "MCL_forwards"
        (fun () ->
          sp def_annot da;
          sp pexp p
        )
        (da.loc, tannot)
  | MCL_backwards p ->
      node "MCL_backwards"
        (fun () ->
          sp def_annot da;
          sp pexp p
        )
        (da.loc, tannot)

let fundef (FD_aux (FD_function (Rec_aux (r, _), t, funcls), a)) =
  node "FD_function"
    (fun () ->
      char ' ';
      ( match r with
      | Rec_nonrec -> add "nonrec"
      | Rec_rec -> add "rec"
      | Rec_measure (p, x) ->
          add "(measure ";
          pat p;
          sp exp x;
          char ')'
      );
      sp type_annot t;
      sp (list funcl) funcls
    )
    a

let type_union (Tu_aux (Tu_ty_id (t, i), da)) =
  add "(Tu_ty_id ";
  def_annot da;
  sp typ t;
  sp id i;
  char ')'

let record_field ((i, t), da) =
  add "(field ";
  def_annot da;
  sp id i;
  sp typ t;
  char ')'

let rec index_range (BF_aux (ir, _)) =
  match ir with
  | BF_single n ->
      add "(BF_single ";
      nexp n;
      char ')'
  | BF_range (x, y) ->
      add "(BF_range ";
      nexp x;
      sp nexp y;
      char ')'
  | BF_concat (x, y) ->
      add "(BF_concat ";
      index_range x;
      sp index_range y;
      char ')'

let type_def (TD_aux (td, a)) =
  match td with
  | TD_abbrev (i, q, arg) ->
      node "TD_abbrev"
        (fun () ->
          sp id i;
          sp quant q;
          sp typ_arg arg
        )
        a
  | TD_record (i, q, fields, flag) ->
      node "TD_record"
        (fun () ->
          sp id i;
          sp quant q;
          sp (list record_field) fields;
          sp bool flag
        )
        a
  | TD_variant (i, q, tus, flag) ->
      node "TD_variant"
        (fun () ->
          sp id i;
          sp quant q;
          sp (list type_union) tus;
          sp bool flag
        )
        a
  | TD_enum (i, members, flag) ->
      node "TD_enum"
        (fun () ->
          sp id i;
          sp
            (list (fun (m, da) ->
                 add "(member ";
                 def_annot da;
                 sp id m;
                 char ')'
             )
            )
            members;
          sp bool flag
        )
        a
  | TD_abstract (i, k, key) ->
      node "TD_abstract"
        (fun () ->
          sp id i;
          sp add (kind_name k);
          char ' ';
          match key with Some parts -> list string parts | None -> char '_'
        )
        a
  | TD_bitfield (i, t, fields) ->
      node "TD_bitfield"
        (fun () ->
          sp id i;
          sp typ t;
          sp
            (list (fun ((f, ir), da) ->
                 add "(bitfield_field ";
                 def_annot da;
                 sp id f;
                 sp index_range ir;
                 char ')'
             )
            )
            fields
        )
        a

let val_spec (VS_aux (VS_val_spec (ts, i, ext), a)) =
  node "VS_val_spec"
    (fun () ->
      sp scheme ts;
      sp id i;
      char ' ';
      match ext with
      | None -> char '_'
      | Some (e : extern) ->
          add "(extern ";
          bool e.pure;
          sp
            (list (fun (target, name) ->
                 char '(';
                 string target;
                 sp string name;
                 char ')'
             )
            )
            e.bindings;
          char ')'
    )
    a

let scattered (SD_aux (sd, a)) =
  match sd with
  | SD_function (i, t) ->
      node "SD_function"
        (fun () ->
          sp id i;
          sp type_annot t
        )
        a
  | SD_funcl f -> node "SD_funcl" (fun () -> sp funcl f) a
  | SD_variant (i, q) ->
      node "SD_variant"
        (fun () ->
          sp id i;
          sp quant q
        )
        a
  | SD_unioncl (i, tu) ->
      node "SD_unioncl"
        (fun () ->
          sp id i;
          sp type_union tu
        )
        a
  | SD_internal_unioncl_record (i, r, q, fields) ->
      node "SD_internal_unioncl_record"
        (fun () ->
          sp id i;
          sp id r;
          sp quant q;
          sp (list record_field) fields
        )
        a
  | SD_mapping (i, t) ->
      node "SD_mapping"
        (fun () ->
          sp id i;
          sp type_annot t
        )
        a
  | SD_mapcl (i, m) ->
      node "SD_mapcl"
        (fun () ->
          sp id i;
          sp mapcl m
        )
        a
  | SD_enum i -> node "SD_enum" (fun () -> sp id i) a
  | SD_enumcl (i, m) ->
      node "SD_enumcl"
        (fun () ->
          sp id i;
          sp id m
        )
        a
  | SD_end i -> node "SD_end" (fun () -> sp id i) a

let rec def (DEF_aux (d, da)) =
  def_annot da;
  char ' ';
  char '(';
  ( match d with
  | DEF_type td ->
      add "DEF_type";
      sp type_def td
  | DEF_constraint c ->
      add "DEF_constraint";
      sp constraint_ c
  | DEF_fundef fd ->
      add "DEF_fundef";
      sp fundef fd
  | DEF_mapdef (MD_aux (MD_mapping (i, t, mapcls), a)) ->
      add "DEF_mapdef";
      sp id i;
      sp type_annot t;
      sp (list mapcl) mapcls;
      annot a
  | DEF_impl f ->
      add "DEF_impl";
      sp funcl f
  | DEF_let (p, x) ->
      add "DEF_let";
      sp pat p;
      sp exp x
  | DEF_val vs ->
      add "DEF_val";
      sp val_spec vs
  | DEF_outcome (OV_aux (OV_outcome (i, ts, q), _), defs) ->
      add "DEF_outcome";
      sp id i;
      sp scheme ts;
      sp quant q;
      sp
        (list (fun nested ->
             char '(';
             def nested;
             char ')'
         )
        )
        defs
  | DEF_instantiation (IN_aux (IN_id i, a), substs) ->
      add "DEF_instantiation";
      sp id i;
      sp
        (list (function
          | IS_aux (IS_typ (v, arg), _) ->
              add "(IS_typ ";
              kid v;
              sp typ_arg arg;
              char ')'
          | IS_aux (IS_id (x, y), _) ->
              add "(IS_id ";
              id x;
              sp id y;
              char ')'
          )
        )
        substs;
      annot a
  | DEF_fixity (prec, n, i) ->
      add "DEF_fixity ";
      add (match prec with Infix -> "infix" | InfixL -> "infixl" | InfixR -> "infixr");
      sp num n;
      sp id i
  | DEF_overload (i, ids) ->
      add "DEF_overload";
      sp id i;
      sp (list id) ids
  | DEF_default (DT_aux (DT_order (Ord_aux (o, _)), _)) ->
      add "DEF_default ";
      add (match o with Ord_inc -> "inc" | Ord_dec -> "dec")
  | DEF_scattered sd ->
      add "DEF_scattered";
      sp scattered sd
  | DEF_measure (i, p, x) ->
      add "DEF_measure";
      sp id i;
      sp pat p;
      sp exp x
  | DEF_loop_measures (i, measures) ->
      add "DEF_loop_measures";
      sp id i;
      sp
        (list (fun (loop, x) ->
             add (match loop with While -> "(while " | Until -> "(until ");
             exp (map_exp_annot (fun (l, ()) -> (l, Type_check.empty_tannot)) x);
             char ')'
         )
        )
        measures
  | DEF_register (DEC_aux (DEC_reg (t, i, init), a)) ->
      add "DEF_register";
      sp typ t;
      sp id i;
      char ' ';
      (match init with Some x -> exp x | None -> char '_');
      annot a
  | DEF_internal_mutrec fds ->
      add "DEF_internal_mutrec";
      sp (list fundef) fds
  | DEF_pragma (name, p) -> (
      add "DEF_pragma";
      sp string name;
      char ' ';
      match p with
      | Pragma_line (s, _) ->
          add "(line ";
          string (Encode.relative_to_sail s);
          char ')'
      | Pragma_structured kvs ->
          add "(structured ";
          list
            (fun (k, v) ->
              char '(';
              string k;
              sp attr_data v;
              char ')'
            )
            kvs;
          char ')'
    )
  );
  char ')'

let write oc (ast : Type_check.typed_ast) =
  Buffer.clear b;
  add (Printf.sprintf "sail-ast %d " Encode.version);
  string (Version.to_string Version.current);
  char '\n';
  Buffer.output_buffer oc b;
  List.iter
    (fun d ->
      Buffer.clear b;
      def d;
      char '\n';
      Buffer.output_buffer oc b
    )
    ast.defs
