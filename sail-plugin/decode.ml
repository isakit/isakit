(* Decoding of the MessagePack stream written by [Encode] back into an untyped
   Sail AST. Every location is Unknown. Information that has no place in an
   untyped AST is attached as attributes of each annotation: the position as
   [pos_attr], the type as [type_attr], and the type instantiation as
   [inst_attr]. Positions of definition annotations are attached to their
   attributes in the same way. File names and pragma arguments starting with
   "sail:" are expanded to paths in [sail_dir]. *)

open Libsail
open Ast
open Ast_util
open Parse_ast.Attribute_data

let type_attr = "isakit_type"
let inst_attr = "isakit_instantiation"
let pos_attr = "isakit_pos"

(* The directory that file names starting with "sail:" are relative to. *)
let sail_dir = ref ""
let sail_prefix = "sail:"

(* The prefix of the location of a decoded loop measure expression, which has
   no attributes to hold its position. *)
let loop_measure_hint = "isakit_pos "

let string_of_position file sl sc el ec = Printf.sprintf "%s:%d:%d-%d:%d" file sl sc el ec

let string_of_inst inst = String.concat ", " (List.map (fun (kid, t) -> string_of_kid kid ^ " = " ^ string_of_typ t) inst)

exception Error of string

let fail what v =
  let buf = Msgpck.StringBuf.to_string v in
  raise (Error (Printf.sprintf "expected %s, got a value of %d bytes" what (Buffer.length buf)))

let l = Parse_ast.Unknown

let to_int = function
  | Msgpck.Int i -> i
  | Msgpck.Int32 i | Msgpck.Uint32 i -> Int32.to_int i
  | Msgpck.Int64 i | Msgpck.Uint64 i -> Int64.to_int i
  | v -> fail "an integer" v

let min_int63 = Nat_big_num.of_int min_int
let max_int63 = Nat_big_num.of_int max_int

let to_num = function
  | Msgpck.String s as v ->
      let n = Nat_big_num.of_string s in
      if Nat_big_num.less_equal min_int63 n && Nat_big_num.less_equal n max_int63 then fail "an integer" v else n
  | v -> Nat_big_num.of_int (to_int v)
let to_str = function Msgpck.String s -> s | v -> fail "a string" v
let to_bool = function Msgpck.Bool b -> b | v -> fail "a boolean" v
let to_list = function Msgpck.List xs -> xs | v -> fail "a list" v
let tag = function
  | Msgpck.List [_] as v -> fail "a constant constructor as an integer" v
  | Msgpck.List (t :: fields) -> (to_int t, fields)
  | v -> (to_int v, [])
let opt f = function Msgpck.Nil -> None | v -> Some (f v)
let plist f v = List.map f (to_list v)
let bad what n = raise (Error (Printf.sprintf "unknown %s tag %d" what n))

let files : (int, string) Hashtbl.t = Hashtbl.create 256
let types : typ array ref = ref [||]
let num_types = ref 0

let add_type t =
  if !num_types = Array.length !types then begin
    let grown = Array.make (max 1024 (2 * !num_types)) unknown_typ in
    Array.blit !types 0 grown 0 !num_types;
    types := grown
  end;
  !types.(!num_types) <- t;
  incr num_types

let to_id = function
  | Msgpck.String s -> Id_aux (Id s, l)
  | Msgpck.List [s] -> Id_aux (Operator (to_str s), l)
  | v -> (
      match to_int v with 0 -> Id_aux (And_bool, l) | 1 -> Id_aux (Or_bool, l) | n -> bad "identifier" n
    )

let to_kid v = Kid_aux (Var (to_str v), l)

let to_kind v =
  K_aux ((match to_int v with 0 -> K_type | 1 -> K_int | 2 -> K_bool | n -> bad "kind" n), l)

let to_kinded_id v =
  match to_list v with [k; kid] -> KOpt_aux (KOpt_kind (to_kind k, to_kid kid), l) | _ -> fail "a kinded id" v

let to_order v = Ord_aux ((match to_int v with 0 -> Ord_inc | 1 -> Ord_dec | n -> bad "order" n), l)
let to_loop v = match to_int v with 0 -> While | 1 -> Until | n -> bad "loop" n

let rec to_attribute_data v =
  let d =
    match tag v with
    | 0, [kvs] ->
        AD_object
          (plist (fun kv -> match to_list kv with [k; v] -> (to_str k, to_attribute_data v) | _ -> fail "a pair" kv) kvs)
    | 1, [ds] -> AD_list (plist to_attribute_data ds)
    | 2, [n] -> AD_num (to_num n)
    | 3, [s] -> AD_string (to_str s)
    | 4, [b] -> AD_bool (to_bool b)
    | n, _ -> bad "attribute data" n
  in
  AD_aux (d, l)

let to_attr v = match to_list v with [n; d] -> (to_str n, opt to_attribute_data d) | _ -> fail "an attribute" v
let to_attrs = function Msgpck.Nil -> [] | v -> plist to_attr v

(* Returns the position as a [pos_attr] attribute, or nothing for nil. *)
let expand_sail_prefix name =
  let n = String.length sail_prefix in
  if String.length name > n && String.sub name 0 n = sail_prefix then
    Filename.concat !sail_dir (String.sub name n (String.length name - n))
  else name

let to_pos = function
  | Msgpck.Nil -> []
  | v -> (
      match List.map to_int (to_list v) with
      | [f; sl; sc; el; ec] ->
          let file = match Hashtbl.find_opt files f with Some f -> f | None -> raise (Error "undefined file") in
          let file = expand_sail_prefix file in
          [(pos_attr, Some (AD_aux (AD_string (string_of_position file sl sc el ec), l)))]
      | _ -> fail "a position" v
    )

let to_uannot ?typ attrs =
  let u = List.fold_right (fun (name, data) u -> add_attribute l name data u) attrs empty_uannot in
  match typ with
  | None -> u
  | Some t -> add_attribute l type_attr (Some (AD_aux (AD_string (string_of_typ t), l))) u

let to_def_annot v : unit def_annot =
  match to_list v with
  | [pos; doc; attrs; priv] ->
      {
        doc_comment =
          opt
            (fun d ->
              match to_list d with
              | [c; t] ->
                  {
                    Parse_ast.contents = to_str c;
                    comment_type =
                      ( match to_int t with
                      | 0 -> Parse_ast.Comment_block
                      | 1 -> Parse_ast.Comment_line
                      | n -> bad "comment" n
                      );
                  }
              | _ -> fail "a doc comment" d
            )
            doc;
        attrs = List.map (fun a -> (l, a)) (to_pos pos @ to_attrs attrs);
        visibility = (if to_bool priv then Private l else Public);
        loc = l;
        env = ();
      }
  | _ -> fail "a definition annotation" v

let rec to_nexp v =
  let n =
    match tag v with
    | 0, [id] -> Nexp_id (to_id id)
    | 1, [kid] -> Nexp_var (to_kid kid)
    | 2, [c] -> Nexp_constant (to_num c)
    | 3, [f; ns] -> Nexp_app (to_id f, plist to_nexp ns)
    | 4, [c; a; b] -> Nexp_if (to_nc c, to_nexp a, to_nexp b)
    | 5, [a; b] -> Nexp_times (to_nexp a, to_nexp b)
    | 6, [a; b] -> Nexp_sum (to_nexp a, to_nexp b)
    | 7, [a; b] -> Nexp_minus (to_nexp a, to_nexp b)
    | 8, [a] -> Nexp_exp (to_nexp a)
    | 9, [a] -> Nexp_neg (to_nexp a)
    | n, _ -> bad "n-expression" n
  in
  Nexp_aux (n, l)

and to_nc v =
  let c =
    match tag v with
    | 0, [a; b] -> NC_equal (to_typ_arg a, to_typ_arg b)
    | 1, [a; b] -> NC_not_equal (to_typ_arg a, to_typ_arg b)
    | 2, [a; b] -> NC_ge (to_nexp a, to_nexp b)
    | 3, [a; b] -> NC_gt (to_nexp a, to_nexp b)
    | 4, [a; b] -> NC_le (to_nexp a, to_nexp b)
    | 5, [a; b] -> NC_lt (to_nexp a, to_nexp b)
    | 6, [n; cs] -> NC_set (to_nexp n, plist to_num cs)
    | 7, [a; b] -> NC_and (to_nc a, to_nc b)
    | 8, [a; b] -> NC_or (to_nc a, to_nc b)
    | 9, [f; args] -> NC_app (to_id f, plist to_typ_arg args)
    | 10, [id] -> NC_id (to_id id)
    | 11, [kid] -> NC_var (to_kid kid)
    | 12, [] -> NC_true
    | 13, [] -> NC_false
    | n, _ -> bad "constraint" n
  in
  NC_aux (c, l)

and to_typ_arg v =
  let a =
    match tag v with
    | 0, [n] -> A_nexp (to_nexp n)
    | 1, [t] -> A_typ (to_typ t)
    | 2, [c] -> A_bool (to_nc c)
    | n, _ -> bad "type argument" n
  in
  A_aux (a, l)

and to_typ v =
  let i = to_int v in
  if i < 0 || i >= !num_types then raise (Error (Printf.sprintf "undefined type %d" i));
  !types.(i)

let to_type_entry v =
  let t =
    match tag v with
    | 0, [] -> Typ_internal_unknown
    | 1, [id] -> Typ_id (to_id id)
    | 2, [kid] -> Typ_var (to_kid kid)
    | 3, [args; ret] -> Typ_fn (plist to_typ args, to_typ ret)
    | 4, [a; b] -> Typ_bidir (to_typ a, to_typ b)
    | 5, [ts] -> Typ_tuple (plist to_typ ts)
    | 6, [id; args] -> Typ_app (to_id id, plist to_typ_arg args)
    | 7, [kids; c; t] -> Typ_exist (plist to_kinded_id kids, to_nc c, to_typ t)
    | n, _ -> bad "type" n
  in
  Typ_aux (t, l)

let to_quant_item v =
  let q =
    match tag v with
    | 0, [k] -> QI_id (to_kinded_id k)
    | 1, [c] -> QI_constraint (to_nc c)
    | n, _ -> bad "quantifier" n
  in
  QI_aux (q, l)

let to_typquant v = plist to_quant_item v

let to_typschm v =
  match to_list v with [q; t] -> TypSchm_aux (TypSchm_ts (to_typquant q, to_typ t), l) | _ -> fail "a type scheme" v

let to_tannot_opt = function
  | Msgpck.Nil -> Typ_annot_opt_aux (Typ_annot_opt_none, l)
  | v -> (
      match to_list v with
      | [q; t] -> Typ_annot_opt_aux (Typ_annot_opt_some (to_typquant q, to_typ t), l)
      | _ -> fail "a type annotation" v
    )

let groups s = List.filter (fun g -> g <> "") (String.split_on_char '_' s)

let non_empty f g =
  match List.init (String.length g) (fun i -> f g.[i]) with x :: xs -> Non_empty (x, xs) | [] -> assert false

let hex_digit = function
  | '0' -> Hex_0
  | '1' -> Hex_1
  | '2' -> Hex_2
  | '3' -> Hex_3
  | '4' -> Hex_4
  | '5' -> Hex_5
  | '6' -> Hex_6
  | '7' -> Hex_7
  | '8' -> Hex_8
  | '9' -> Hex_9
  | 'A' | 'a' -> Hex_A
  | 'B' | 'b' -> Hex_B
  | 'C' | 'c' -> Hex_C
  | 'D' | 'd' -> Hex_D
  | 'E' | 'e' -> Hex_E
  | 'F' | 'f' -> Hex_F
  | c -> raise (Error (Printf.sprintf "bad hexadecimal digit %c" c))

let bin_digit = function '0' -> Bin_0 | '1' -> Bin_1 | c -> raise (Error (Printf.sprintf "bad binary digit %c" c))

let to_rational n d = Util.Rational.to_rocq (Q.make (to_num n) (to_num d))

let to_lit v =
  let lit =
    match tag v with
    | 0, [] -> L_unit
    | 1, [] -> L_true
    | 2, [] -> L_false
    | 3, [n] -> L_num (to_num n)
    | 4, [s] -> L_hex (List.map (non_empty hex_digit) (groups (to_str s)))
    | 5, [s] -> L_bin (List.map (non_empty bin_digit) (groups (to_str s)))
    | 6, [s] -> L_string (to_str s)
    | 7, [n; d] -> L_real (to_rational n d)
    | n, _ -> bad "literal" n
  in
  L_aux (lit, l)

let to_bits v =
  let s = to_str v in
  List.init (String.length s) (fun i ->
      match s.[i] with '0' -> Bit.B0 | '1' -> Bit.B1 | c -> raise (Error (Printf.sprintf "bad bit %c" c))
  )

let rec to_value v =
  match tag v with
  | 0, [bs] -> V_bitvector (to_bits bs)
  | 1, [vs] -> V_vector (plist to_value vs)
  | 2, [vs] -> V_list (plist to_value vs)
  | 3, [n] -> V_int (to_num n)
  | 4, [n; d] -> V_real (to_rational n d)
  | 5, [b] -> V_bool (to_bool b)
  | 6, [vs] -> V_tuple (plist to_value vs)
  | 7, [] -> V_unit
  | 8, [s] -> V_string (to_str s)
  | 9, [id] -> V_ref (to_id id)
  | 10, [id] -> V_member (to_id id)
  | 11, [id; vs] -> V_ctor (to_id id, plist to_value vs)
  | 12, [fs] -> V_record (plist (fun f -> match to_list f with [id; v] -> (to_id id, to_value v) | _ -> fail "a field" f) fs)
  | n, _ -> bad "value" n

let rec to_typ_pat v =
  let tp =
    match tag v with
    | 0, [] -> TP_wild
    | 1, [kid] -> TP_var (to_kid kid)
    | 2, [id; tps] -> TP_app (to_id id, plist to_typ_pat tps)
    | n, _ -> bad "type pattern" n
  in
  TP_aux (tp, l)

let to_struct_name = function Msgpck.Nil -> SN_anon | v -> SN_id (to_id v)

let annot_uannot pos typ attrs inst =
  let u = to_uannot ?typ:(opt to_typ typ) (to_pos pos @ to_attrs attrs) in
  match inst with
  | Msgpck.Nil -> u
  | inst ->
      let inst = plist (fun p -> match to_list p with [kid; t] -> (to_kid kid, to_typ t) | _ -> fail "a binding" p) inst in
      add_attribute l inst_attr (Some (AD_aux (AD_string (string_of_inst inst), l))) u

let to_annot v =
  match to_list v with [pos; typ; attrs; inst] -> (l, annot_uannot pos typ attrs inst) | _ -> fail "an annotation" v

let annotated to_desc v =
  match to_list v with
  | [pos; desc; typ; attrs; inst] -> (to_desc desc, (l, annot_uannot pos typ attrs inst))
  | _ -> fail "an annotated node" v

let to_field f g v = match to_list v with [id; x] -> (to_id id, g x) | _ -> fail f v

let rec to_pat v =
  let p, annot = annotated to_pat_desc v in
  P_aux (p, annot)

and to_pat_desc v =
  match tag v with
  | 0, [lit] -> P_lit (to_lit lit)
  | 1, [] -> P_wild
  | 2, [a; b] -> P_or (to_pat a, to_pat b)
  | 3, [p] -> P_not (to_pat p)
  | 4, [p; id] -> P_as (to_pat p, to_id id)
  | 5, [t; p] -> P_typ (to_typ t, to_pat p)
  | 6, [id] -> P_id (to_id id)
  | 7, [p; tp] -> P_var (to_pat p, to_typ_pat tp)
  | 8, [id; ps] -> P_app (to_id id, plist to_pat ps)
  | 9, [ps] -> P_vector (plist to_pat ps)
  | 10, [ps] -> P_vector_concat (plist to_pat ps)
  | 11, [id; a; b] -> P_vector_subrange (to_id id, to_num a, to_num b)
  | 12, [ps] -> P_tuple (plist to_pat ps)
  | 13, [ps] -> P_list (plist to_pat ps)
  | 14, [a; b] -> P_cons (to_pat a, to_pat b)
  | 15, [ps] -> P_string_append (plist to_pat ps)
  | 16, [sn; fps; wild] ->
      P_struct (to_struct_name sn, plist (to_field "a field pattern" to_pat) fps, if to_bool wild then FP_wild l else FP_no_wild)
  | n, _ -> bad "pattern" n

let rec to_mpat v =
  let p, annot = annotated to_mpat_desc v in
  MP_aux (p, annot)

and to_mpat_desc v =
  match tag v with
  | 0, [lit] -> MP_lit (to_lit lit)
  | 1, [id] -> MP_id (to_id id)
  | 2, [id; ps] -> MP_app (to_id id, plist to_mpat ps)
  | 3, [ps] -> MP_vector (plist to_mpat ps)
  | 4, [ps] -> MP_vector_concat (plist to_mpat ps)
  | 5, [id; a; b] -> MP_vector_subrange (to_id id, to_num a, to_num b)
  | 6, [ps] -> MP_tuple (plist to_mpat ps)
  | 7, [ps] -> MP_list (plist to_mpat ps)
  | 8, [a; b] -> MP_cons (to_mpat a, to_mpat b)
  | 9, [ps] -> MP_string_append (plist to_mpat ps)
  | 10, [p; t] -> MP_typ (to_mpat p, to_typ t)
  | 11, [p; id] -> MP_as (to_mpat p, to_id id)
  | 12, [sn; fps] -> MP_struct (to_struct_name sn, plist (to_field "a field pattern" to_mpat) fps)
  | n, _ -> bad "mapping pattern" n

let rec to_exp v =
  let e, annot = annotated to_exp_desc v in
  E_aux (e, annot)

and to_exp_desc v =
  match tag v with
  | 0, [es] -> E_block (plist to_exp es)
  | 1, [id] -> E_id (to_id id)
  | 2, [lit] -> E_lit (to_lit lit)
  | 3, [t; e] -> E_typ (to_typ t, to_exp e)
  | 4, [f; es] -> E_app (to_id f, plist to_exp es)
  | 5, [es] -> E_tuple (plist to_exp es)
  | 6, [c; t; e] -> E_if (to_exp c, to_exp t, to_exp e)
  | 7, [loop; m; c; body] ->
      let m = match m with Msgpck.Nil -> Measure_none | m -> Measure_some (to_exp m) in
      E_loop (to_loop loop, Measure_aux (m, l), to_exp c, to_exp body)
  | 8, [id; a; b; step; ord; body] -> E_for (to_id id, to_exp a, to_exp b, to_exp step, to_order ord, to_exp body)
  | 9, [es] -> E_vector (plist to_exp es)
  | 10, [a; b] -> E_vector_append (to_exp a, to_exp b)
  | 11, [es] -> E_list (plist to_exp es)
  | 12, [a; b] -> E_cons (to_exp a, to_exp b)
  | 13, [sn; fs] -> E_struct (to_struct_name sn, plist to_fexp fs)
  | 14, [e; fs] -> E_struct_update (to_exp e, plist to_fexp fs)
  | 15, [e; id] -> E_field (to_exp e, to_id id)
  | 16, [e; arms] -> E_match (to_exp e, plist (fun a -> to_pexp a) arms)
  | 17, [p; a; b] -> E_let (to_pat p, to_exp a, to_exp b)
  | 18, [le; e] -> E_assign (to_lexp le, to_exp e)
  | 19, [n] -> E_sizeof (to_nexp n)
  | 20, [e] -> E_return (to_exp e)
  | 21, [e] -> E_exit (to_exp e)
  | 22, [keys] -> E_config (plist to_str keys)
  | 23, [id] -> E_ref (to_id id)
  | 24, [e] -> E_throw (to_exp e)
  | 25, [e; arms] -> E_try (to_exp e, plist (fun a -> to_pexp a) arms)
  | 26, [a; b] -> E_assert (to_exp a, to_exp b)
  | 27, [le; a; b] -> E_var (to_lexp le, to_exp a, to_exp b)
  | 28, [] -> E_undef
  | 29, [p; a; b] -> E_internal_plet (to_pat p, to_exp a, to_exp b)
  | 30, [e] -> E_internal_return (to_exp e)
  | 31, [v] -> E_internal_value (to_value v)
  | 32, [c; e] -> E_internal_assume (to_nc c, to_exp e)
  | 33, [c] -> E_constraint (to_nc c)
  | 34, [scrutinee; arms; links; final] ->
      let body = ref (to_exp final) in
      List.iter
        (fun link ->
          match to_list link with
          | [annot; scrutinee; arms] ->
              let annot = to_annot annot in
              body := E_aux (E_match (to_exp scrutinee, to_arms arms !body), annot)
          | _ -> fail "a match link" link
        )
        (List.rev (to_list links));
      E_match (to_exp scrutinee, to_arms arms !body)
  | n, _ -> bad "expression" n

and to_arms arms last_body =
  let arms = to_list arms in
  let n = List.length arms in
  List.mapi (fun i a -> if i = n - 1 then to_pexp ~body:last_body a else to_pexp a) arms

and to_fexp v =
  match to_list v with
  | [annot; id; e] -> FE_aux (FE_fexp (to_id id, to_exp e), to_annot annot)
  | _ -> fail "a field" v

and to_pexp ?body v =
  match to_list v with
  | [annot; p; g; e] ->
      let p = to_pat p in
      let e = match body with Some b -> b | None -> to_exp e in
      let pexp = match g with Msgpck.Nil -> Pat_exp (p, e) | g -> Pat_when (p, to_exp g, e) in
      Pat_aux (pexp, to_annot annot)
  | _ -> fail "a match arm" v

and to_lexp v =
  let le, annot = annotated to_lexp_desc v in
  LE_aux (le, annot)

and to_lexp_desc v =
  match tag v with
  | 0, [id] -> LE_id (to_id id)
  | 1, [e] -> LE_deref (to_exp e)
  | 2, [t; id] -> LE_typ (to_typ t, to_id id)
  | 3, [les] -> LE_tuple (plist to_lexp les)
  | 4, [les] -> LE_vector_concat (plist to_lexp les)
  | 5, [le; e] -> LE_vector (to_lexp le, to_exp e)
  | 6, [le; a; b] -> LE_vector_range (to_lexp le, to_exp a, to_exp b)
  | 7, [le; id] -> LE_field (to_lexp le, to_id id)
  | n, _ -> bad "l-expression" n

let to_mpexp v =
  match to_list v with
  | [annot; p; g] ->
      let p = to_mpat p in
      let m = match g with Msgpck.Nil -> MPat_pat p | g -> MPat_when (p, to_exp g) in
      MPat_aux (m, to_annot annot)
  | _ -> fail "a mapping arm" v

let to_funcl v =
  match to_list v with
  | [da; annot; id; pexp] -> FCL_aux (FCL_funcl (to_id id, to_pexp pexp), (to_def_annot da, snd (to_annot annot)))
  | _ -> fail "a function clause" v

let to_mapcl v =
  match to_list v with
  | [da; annot; desc] ->
      let cl =
        match tag desc with
        | 0, [a; b] -> MCL_bidir (to_mpexp a, to_mpexp b)
        | 1, [p] -> MCL_forwards (to_pexp p)
        | 2, [p] -> MCL_backwards (to_pexp p)
        | n, _ -> bad "mapping clause" n
      in
      MCL_aux (cl, (to_def_annot da, snd (to_annot annot)))
  | _ -> fail "a mapping clause" v

let to_rec_opt v =
  let r =
    match tag v with
    | 0, [] -> Rec_nonrec
    | 1, [] -> Rec_rec
    | 2, [p; e] -> Rec_measure (to_pat p, to_exp e)
    | n, _ -> bad "recursion" n
  in
  Rec_aux (r, l)

let to_fundef v =
  match to_list v with
  | [annot; r; t; funcls] -> FD_aux (FD_function (to_rec_opt r, to_tannot_opt t, plist to_funcl funcls), to_annot annot)
  | _ -> fail "a function definition" v

let to_type_union v =
  match to_list v with
  | [da; t; id] -> Tu_aux (Tu_ty_id (to_typ t, to_id id), to_def_annot da)
  | _ -> fail "a union constructor" v

let rec to_index_range v =
  let ir =
    match tag v with
    | 0, [n] -> BF_single (to_nexp n)
    | 1, [a; b] -> BF_range (to_nexp a, to_nexp b)
    | 2, [a; b] -> BF_concat (to_index_range a, to_index_range b)
    | n, _ -> bad "index range" n
  in
  BF_aux (ir, l)

let to_record_field v =
  match to_list v with [da; id; t] -> ((to_id id, to_typ t), to_def_annot da) | _ -> fail "a record field" v

let to_type_def_desc v =
  match tag v with
  | 0, [id; q; arg] -> TD_abbrev (to_id id, to_typquant q, to_typ_arg arg)
  | 1, [id; q; fields; b] -> TD_record (to_id id, to_typquant q, plist to_record_field fields, to_bool b)
  | 2, [id; q; tus; b] -> TD_variant (to_id id, to_typquant q, plist to_type_union tus, to_bool b)
  | 3, [id; members; b] ->
      TD_enum
        ( to_id id,
          plist (fun m -> match to_list m with [da; id] -> (to_id id, to_def_annot da) | _ -> fail "a member" m) members,
          to_bool b
        )
  | 4, [id; k; key] -> TD_abstract (to_id id, to_kind k, opt (plist to_str) key)
  | 5, [id; t; fields] ->
      TD_bitfield
        ( to_id id,
          to_typ t,
          plist
            (fun f ->
              match to_list f with
              | [da; id; ir] -> ((to_id id, to_index_range ir), to_def_annot da)
              | _ -> fail "a bitfield field" f
            )
            fields
        )
  | n, _ -> bad "type definition" n

let to_type_def v =
  match to_list v with [annot; td] -> TD_aux (to_type_def_desc td, to_annot annot) | _ -> fail "a type definition" v

let to_val_spec v =
  match to_list v with
  | [annot; ts; id; ext] ->
      let ext =
        opt
          (fun e ->
            match to_list e with
            | [pure; bindings] ->
                {
                  Coq_extern.pure = to_bool pure;
                  bindings =
                    plist (fun b -> match to_list b with [t; n] -> (to_str t, to_str n) | _ -> fail "a binding" b) bindings;
                }
            | _ -> fail "an extern" e
          )
          ext
      in
      VS_aux (VS_val_spec (to_typschm ts, to_id id, ext), to_annot annot)
  | _ -> fail "a value specification" v

let to_scattered_desc v =
  match tag v with
  | 0, [id; t] -> SD_function (to_id id, to_tannot_opt t)
  | 1, [funcl] -> SD_funcl (to_funcl funcl)
  | 2, [id; q] -> SD_variant (to_id id, to_typquant q)
  | 3, [id; tu] -> SD_unioncl (to_id id, to_type_union tu)
  | 4, [id; rid; q; fields] -> SD_internal_unioncl_record (to_id id, to_id rid, to_typquant q, plist to_record_field fields)
  | 5, [id; t] -> SD_mapping (to_id id, to_tannot_opt t)
  | 6, [id; mapcl] -> SD_mapcl (to_id id, to_mapcl mapcl)
  | 7, [id] -> SD_enum (to_id id)
  | 8, [id; member] -> SD_enumcl (to_id id, to_id member)
  | 9, [id] -> SD_end (to_id id)
  | n, _ -> bad "scattered definition" n

let to_scattered v =
  match to_list v with [annot; sd] -> SD_aux (to_scattered_desc sd, to_annot annot) | _ -> fail "a scattered definition" v

let to_subst v =
  let s =
    match tag v with
    | 0, [kid; arg] -> IS_typ (to_kid kid, to_typ_arg arg)
    | 1, [a; b] -> IS_id (to_id a, to_id b)
    | n, _ -> bad "substitution" n
  in
  IS_aux (s, l)

let to_pragma v =
  match tag v with
  | 0, [s] -> Pragma_line (expand_sail_prefix (to_str s), l)
  | 1, [kvs] ->
      Pragma_structured
        (plist (fun kv -> match to_list kv with [k; v] -> (to_str k, to_attribute_data v) | _ -> fail "a pair" kv) kvs)
  | n, _ -> bad "pragma" n

let rec to_def v : untyped_def =
  match to_list v with
  | [da; desc] ->
      let d =
        match tag desc with
        | 0, [td] -> DEF_type (to_type_def td)
        | 1, [c] -> DEF_constraint (to_nc c)
        | 2, [fd] -> DEF_fundef (to_fundef fd)
        | 3, [annot; id; t; mapcls] ->
            DEF_mapdef (MD_aux (MD_mapping (to_id id, to_tannot_opt t, plist to_mapcl mapcls), to_annot annot))
        | 4, [funcl] -> DEF_impl (to_funcl funcl)
        | 5, [p; e] -> DEF_let (to_pat p, to_exp e)
        | 6, [vs] -> DEF_val (to_val_spec vs)
        | 7, [id; ts; q; defs] -> DEF_outcome (OV_aux (OV_outcome (to_id id, to_typschm ts, to_typquant q), l), plist to_def defs)
        | 8, [annot; id; substs] -> DEF_instantiation (IN_aux (IN_id (to_id id), to_annot annot), plist to_subst substs)
        | 9, [prec; n; id] ->
            let prec = match to_int prec with 0 -> Infix | 1 -> InfixL | 2 -> InfixR | n -> bad "precedence" n in
            DEF_fixity (prec, to_num n, to_id id)
        | 10, [id; ids] -> DEF_overload (to_id id, plist to_id ids)
        | 11, [o] -> DEF_default (DT_aux (DT_order (to_order o), l))
        | 12, [sd] -> DEF_scattered (to_scattered sd)
        | 13, [id; p; e] -> DEF_measure (to_id id, to_pat p, to_exp e)
        | 14, [id; measures] ->
            DEF_loop_measures
              ( to_id id,
                plist
                  (fun m ->
                    match to_list m with
                    | [loop; e] ->
                        let loc (_, u) =
                          match get_attribute pos_attr u with
                          | Some (_, Some (AD_aux (AD_string p, _))) -> (Parse_ast.Hint (loop_measure_hint ^ p, l, l), ())
                          | _ -> (l, ())
                        in
                        (to_loop loop, map_exp_annot loc (to_exp e))
                    | _ -> fail "a loop measure" m
                  )
                  measures
              )
        | 15, [annot; t; id; e] -> DEF_register (DEC_aux (DEC_reg (to_typ t, to_id id, opt to_exp e), to_annot annot))
        | 16, [fds] -> DEF_internal_mutrec (plist to_fundef fds)
        | 17, [name; p] -> DEF_pragma (to_str name, to_pragma p)
        | n, _ -> bad "definition" n
      in
      DEF_aux (d, to_def_annot da)
  | _ -> fail "a definition" v

(* Reads a serialized AST and returns its definitions. *)
let read_ast contents =
  Hashtbl.reset files;
  types := [||];
  num_types := 0;
  let pos = ref 0 in
  let next () =
    let n, v = Msgpck.StringBuf.read ~pos:!pos contents in
    pos := !pos + n;
    v
  in
  ( match next () with
  | Msgpck.List (Msgpck.String "sail-ast" :: v :: _) when to_int v = Encode.version -> ()
  | _ -> raise (Error "bad header")
  );
  let defs = ref [] in
  while !pos < String.length contents do
    match tag (next ()) with
    | 0, [f] -> Hashtbl.add files (Hashtbl.length files) (to_str f)
    | 1, [t] -> add_type (to_type_entry t)
    | 2, [d] -> defs := to_def d :: !defs
    | n, _ -> bad "entry" n
  done;
  List.rev !defs
