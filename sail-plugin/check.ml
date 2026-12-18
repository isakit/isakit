(* Self-test of the serializer. The output is decoded with [Decode], and the
   original AST is given the attributes that the decoder attaches, computed
   from the type checker and the source locations. Each definition of both is
   rendered as the output of Pretty_print_sail followed by every annotation,
   every definition annotation, and the fields that Pretty_print_sail does not
   print, and the renderings are compared. *)

open Libsail
open Ast
open Ast_defs
open Ast_util
open Ast_compare
open Parse_ast.Attribute_data

let unknown = Parse_ast.Unknown
let string_data s = Some (AD_aux (AD_string s, unknown))

(* The position of a location as the decoder renders it, from the path that
   Sail read the file from. *)
let position_string l =
  match Reporting.simp_loc l with
  | None -> None
  | Some (p1, _) when Sail_file.handle_equal p1.pos_fname Sail_file.dummy -> None
  | Some (p1, p2) ->
      let path = Sail_file.to_path p1.pos_fname in
      let name = Sail_file.Path.to_string path in
      let name = if Sail_file.Path.is_virtual path then "virtual:" ^ name else name in
      Some (Decode.string_of_position name p1.pos_lnum (p1.pos_cnum - p1.pos_bol) p2.pos_lnum (p2.pos_cnum - p2.pos_bol))

let loop_measure_position l =
  let hint = Decode.loop_measure_hint in
  let n = String.length hint in
  match l with
  | Parse_ast.Hint (s, _, _) when String.length s >= n && String.sub s 0 n = hint -> String.sub s n (String.length s - n)
  | l -> Option.value ~default:"-" (position_string l)

let original_annot (l, tannot) =
  let add name value u = match value with Some s -> add_attribute unknown name (string_data s) u | None -> u in
  let typ = Option.map (fun (_, t) -> string_of_typ t) (Type_check.destruct_tannot tannot) in
  let inst =
    match Type_check.get_instantiations tannot with
    | None -> None
    | Some inst -> (
        let types = KBindings.fold (fun kid (A_aux (a, _)) acc -> match a with A_typ t -> (kid, t) :: acc | _ -> acc) inst [] in
        match List.rev types with
        | [] -> None
        | types -> Some (String.concat ", " (List.map (fun (kid, t) -> string_of_kid kid ^ " = " ^ string_of_typ t) types))
      )
  in
  let u = Type_check.untyped_annot tannot in
  (l, u |> add Decode.pos_attr (position_string l) |> add Decode.type_attr typ |> add Decode.inst_attr inst)

let original_def_annot (da : unit def_annot) =
  match position_string da.loc with
  | Some p -> { da with attrs = (unknown, (Decode.pos_attr, string_data p)) :: da.attrs }
  | None -> da

let map_funcl f (FCL_aux (fcl, (da, a))) = FCL_aux (fcl, (f da, a))
let map_mapcl f (MCL_aux (cl, (da, a))) = MCL_aux (cl, (f da, a))
let map_fundef f (FD_aux (FD_function (r, t, fcls), a)) = FD_aux (FD_function (r, t, List.map (map_funcl f) fcls), a)
let map_union f (Tu_aux (tu, da)) = Tu_aux (tu, f da)
let map_field f (x, da) = (x, f da)

let map_type_def f (TD_aux (td, a)) =
  let td =
    match td with
    | TD_record (id, q, fields, b) -> TD_record (id, q, List.map (map_field f) fields, b)
    | TD_variant (id, q, tus, b) -> TD_variant (id, q, List.map (map_union f) tus, b)
    | TD_enum (id, members, b) -> TD_enum (id, List.map (map_field f) members, b)
    | TD_bitfield (id, t, fields) -> TD_bitfield (id, t, List.map (map_field f) fields)
    | td -> td
  in
  TD_aux (td, a)

let map_scattered f (SD_aux (sd, a)) =
  let sd =
    match sd with
    | SD_funcl fcl -> SD_funcl (map_funcl f fcl)
    | SD_unioncl (id, tu) -> SD_unioncl (id, map_union f tu)
    | SD_internal_unioncl_record (id, rid, q, fields) -> SD_internal_unioncl_record (id, rid, q, List.map (map_field f) fields)
    | SD_mapcl (id, mcl) -> SD_mapcl (id, map_mapcl f mcl)
    | sd -> sd
  in
  SD_aux (sd, a)

(* Applies [f] to every definition annotation of a definition. *)
let rec map_def_annots f (DEF_aux (d, da)) =
  let d =
    match d with
    | DEF_type td -> DEF_type (map_type_def f td)
    | DEF_fundef fd -> DEF_fundef (map_fundef f fd)
    | DEF_mapdef (MD_aux (MD_mapping (id, t, mcls), a)) -> DEF_mapdef (MD_aux (MD_mapping (id, t, List.map (map_mapcl f) mcls), a))
    | DEF_impl fcl -> DEF_impl (map_funcl f fcl)
    | DEF_outcome (o, defs) -> DEF_outcome (o, List.map (map_def_annots f) defs)
    | DEF_scattered sd -> DEF_scattered (map_scattered f sd)
    | DEF_internal_mutrec fds -> DEF_internal_mutrec (List.map (map_fundef f) fds)
    | d -> d
  in
  DEF_aux (d, f da)

let original_defs (ast : Type_check.typed_ast) =
  List.map
    (fun d -> map_def_annot original_annot d |> map_def_def_annot Type_check.strip_def_annot |> map_def_annots original_def_annot)
    ast.defs

let string_of_attrs attrs = String.concat " " (List.map (fun (name, data) -> string_of_attribute name data) attrs)

let string_of_tannot_opt (Typ_annot_opt_aux (t, _)) =
  match t with Typ_annot_opt_none -> "none" | Typ_annot_opt_some (q, t) -> string_of_typquant q ^ " " ^ string_of_typ t

let doc_string doc = Pretty_print_sail.Document.to_string doc

(* Renders what Pretty_print_sail omits: the annotations of all nodes, the
   definition annotations, recursion, type annotations of functions and
   mappings, the flags of record, union, and enumeration definitions, and the
   positions of loop measures. *)
let render_extras d =
  let b = Buffer.create 1024 in
  let line s =
    Buffer.add_string b s;
    Buffer.add_char b '\n'
  in
  ignore
    (map_def_annot
       (fun ((_, u) as a) ->
         line ("annot " ^ string_of_attrs (List.map (fun (_, n, d) -> (n, d)) (get_attributes u)));
         a
       )
       d
    );
  ignore
    (map_def_annots
       (fun (da : unit def_annot) ->
         let doc = match da.doc_comment with Some c -> c.contents | None -> "" in
         line
           (Printf.sprintf "def_annot %s [%s] %b" (string_of_attrs (List.map snd da.attrs)) (String.escaped doc)
              (match da.visibility with Private _ -> true | Public -> false)
           );
         da
       )
       d
    );
  let fundef (FD_aux (FD_function (Rec_aux (r, _), t, _), _)) =
    let r =
      match r with
      | Rec_nonrec -> "nonrec"
      | Rec_rec -> "rec"
      | Rec_measure (p, e) ->
          "measure " ^ doc_string (Pretty_print_sail.doc_pat p) ^ " " ^ doc_string (Pretty_print_sail.doc_exp e)
    in
    line ("fundef " ^ r ^ " " ^ string_of_tannot_opt t)
  in
  let rec def (DEF_aux (d, _)) =
    match d with
    | DEF_fundef fd -> fundef fd
    | DEF_internal_mutrec fds -> List.iter fundef fds
    | DEF_mapdef (MD_aux (MD_mapping (_, t, _), _)) -> line ("mapdef " ^ string_of_tannot_opt t)
    | DEF_scattered (SD_aux ((SD_function (_, t) | SD_mapping (_, t)), _)) -> line ("scattered " ^ string_of_tannot_opt t)
    | DEF_type (TD_aux ((TD_record (_, _, _, flag) | TD_variant (_, _, _, flag) | TD_enum (_, _, flag)), _)) ->
        line (Printf.sprintf "flag %b" flag)
    | DEF_outcome (_, defs) -> List.iter def defs
    | DEF_loop_measures (_, measures) ->
        List.iter
          (fun (_, e) ->
            ignore
              (map_exp_annot
                 (fun ((l, ()) as a) ->
                   line ("loop_measure " ^ loop_measure_position l);
                   a
                 )
                 e
              )
          )
          measures
    | _ -> ()
  in
  def d;
  Buffer.contents b

let render d = doc_string (Pretty_print_sail.doc_def d) ^ "\n" ^ render_extras d

let read_file name =
  let ic = open_in_bin name in
  let s = really_input_string ic (in_channel_length ic) in
  close_in ic;
  s

let run ~sail_dir out ast =
  let original = original_defs ast in
  Decode.sail_dir := sail_dir;
  let decoded = Decode.read_ast (read_file out) in
  let dir = Encode.strip_trailing_slashes sail_dir ^ "/" in
  Hashtbl.iter
    (fun _ name ->
      if String.length name >= String.length dir && String.sub name 0 (String.length dir) = dir then
        failwith ("isakit check: the file name " ^ name ^ " is in the Sail directory")
    )
    Decode.files;
  if List.length original <> List.length decoded then
    failwith
      (Printf.sprintf "isakit check: %d definitions serialized, %d decoded" (List.length original) (List.length decoded));
  let orig_oc = open_out (out ^ ".orig.sail") in
  let dec_oc = open_out (out ^ ".decoded.sail") in
  let mismatches = ref 0 in
  List.iter2
    (fun a b ->
      let a = render a and b = render b in
      if a <> b then begin
        incr mismatches;
        output_string orig_oc (a ^ "\n");
        output_string dec_oc (b ^ "\n")
      end
    )
    original decoded;
  close_out orig_oc;
  close_out dec_oc;
  if !mismatches = 0 then begin
    Sys.remove (out ^ ".orig.sail");
    Sys.remove (out ^ ".decoded.sail");
    Printf.printf "isakit check: %d definitions match\n%!" (List.length original)
  end
  else
    failwith
      (Printf.sprintf "isakit check: %d of %d definitions differ, see %s.orig.sail and %s.decoded.sail" !mismatches
         (List.length original) out out
      )
