#ifndef SLKIT_DIALECT_ASL_ASLATTRIBUTES_TD
#define SLKIT_DIALECT_ASL_ASLATTRIBUTES_TD

include "slkit/Dialect/ASL/ASLDialect.td"
include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/EnumAttr.td"

// SubprogramType: procedure, function, getter, setter

def ASL_SPT_Procedure : I32EnumAttrCase<"Procedure", 0, "procedure">;
def ASL_SPT_Function  : I32EnumAttrCase<"Function",  1, "function">;
def ASL_SPT_Getter    : I32EnumAttrCase<"Getter",    2, "getter">;
def ASL_SPT_Setter    : I32EnumAttrCase<"Setter",    3, "setter">;

def ASL_SubprogramType : I32EnumAttr<"SubprogramType",
    "ASL subprogram type kind", [
      ASL_SPT_Procedure, ASL_SPT_Function, ASL_SPT_Getter, ASL_SPT_Setter
    ]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def SubprogramTypeAttr
    : EnumAttr<ASL_Dialect, ASL_SubprogramType, "subprogram_type">;

// DeclKeyword: var, let

def ASL_DK_Var : I32EnumAttrCase<"Var", 0, "var">;
def ASL_DK_Let : I32EnumAttrCase<"Let", 1, "let">;

def ASL_DeclKeyword : I32EnumAttr<"DeclKeyword",
    "ASL declaration keyword", [ASL_DK_Var, ASL_DK_Let]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def DeclKeywordAttr
    : EnumAttr<ASL_Dialect, ASL_DeclKeyword, "decl_keyword">;

// GlobalDeclKeyword: constant, config, let, var

def ASL_GDK_Constant : I32EnumAttrCase<"Constant", 0, "constant">;
def ASL_GDK_Config   : I32EnumAttrCase<"Config",   1, "config">;
def ASL_GDK_Let      : I32EnumAttrCase<"Let",      2, "let">;
def ASL_GDK_Var      : I32EnumAttrCase<"Var",      3, "var">;

def ASL_GlobalDeclKeyword : I32EnumAttr<"GlobalDeclKeyword",
    "ASL global declaration keyword", [
      ASL_GDK_Constant, ASL_GDK_Config, ASL_GDK_Let, ASL_GDK_Var
    ]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def GlobalDeclKeywordAttr
    : EnumAttr<ASL_Dialect, ASL_GlobalDeclKeyword, "global_decl_keyword">;

// ForDirection: up, down

def ASL_FD_Up   : I32EnumAttrCase<"Up",   0, "up">;
def ASL_FD_Down : I32EnumAttrCase<"Down", 1, "down">;

def ASL_ForDirection : I32EnumAttr<"ForDirection",
    "ASL for-loop direction", [ASL_FD_Up, ASL_FD_Down]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def ForDirectionAttr
    : EnumAttr<ASL_Dialect, ASL_ForDirection, "for_direction">;

// FuncQualifier: pure, readonly, noreturn

def ASL_FQ_Pure     : I32EnumAttrCase<"Pure",     0, "pure">;
def ASL_FQ_Readonly : I32EnumAttrCase<"Readonly", 1, "readonly">;
def ASL_FQ_Noreturn : I32EnumAttrCase<"Noreturn", 2, "noreturn">;

def ASL_FuncQualifier : I32EnumAttr<"FuncQualifier",
    "ASL function qualifier", [
      ASL_FQ_Pure, ASL_FQ_Readonly, ASL_FQ_Noreturn
    ]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def FuncQualifierAttr
    : EnumAttr<ASL_Dialect, ASL_FuncQualifier, "func_qualifier">;

// OverrideInfo: impdef, implementation

def ASL_OI_Impdef         : I32EnumAttrCase<"Impdef",         0, "impdef">;
def ASL_OI_Implementation : I32EnumAttrCase<"Implementation", 1, "implementation">;

def ASL_OverrideInfo : I32EnumAttr<"OverrideInfo",
    "ASL override info", [ASL_OI_Impdef, ASL_OI_Implementation]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def OverrideInfoAttr
    : EnumAttr<ASL_Dialect, ASL_OverrideInfo, "override_info">;

// ConstraintKindType: unconstrained, constrained, pending, parameterized

def ASL_CK_Unconstrained : I32EnumAttrCase<"Unconstrained", 0, "unconstrained">;
def ASL_CK_Constrained   : I32EnumAttrCase<"Constrained",   1, "constrained">;
def ASL_CK_Pending       : I32EnumAttrCase<"Pending",       2, "pending">;
def ASL_CK_Parameterized : I32EnumAttrCase<"Parameterized", 3, "parameterized">;

def ASL_ConstraintKindType : I32EnumAttr<"ConstraintKindType",
    "ASL constraint kind", [
      ASL_CK_Unconstrained, ASL_CK_Constrained,
      ASL_CK_Pending, ASL_CK_Parameterized
    ]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def ConstraintKindTypeAttr
    : EnumAttr<ASL_Dialect, ASL_ConstraintKindType, "constraint_kind_type">;

// PrecisionLoss: full, lost

def ASL_PL_Full : I32EnumAttrCase<"Full", 0, "full">;
def ASL_PL_Lost : I32EnumAttrCase<"Lost", 1, "lost">;

def ASL_PrecisionLoss : I32EnumAttr<"PrecisionLoss",
    "ASL precision loss", [ASL_PL_Full, ASL_PL_Lost]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def PrecisionLossAttr
    : EnumAttr<ASL_Dialect, ASL_PrecisionLoss, "precision_loss">;

// BitFieldKind: simple, nested, type

def ASL_BFK_Simple : I32EnumAttrCase<"Simple", 0, "simple">;
def ASL_BFK_Nested : I32EnumAttrCase<"Nested", 1, "nested">;
def ASL_BFK_Type   : I32EnumAttrCase<"Type",   2, "type">;

def ASL_BitFieldKind : I32EnumAttr<"BitFieldKind",
    "ASL bitfield kind", [ASL_BFK_Simple, ASL_BFK_Nested, ASL_BFK_Type]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def BitFieldKindAttr
    : EnumAttr<ASL_Dialect, ASL_BitFieldKind, "bitfield_kind">;

// ArrayIndexKind: int_type, enum_type

def ASL_AIK_IntType  : I32EnumAttrCase<"IntType",  0, "int_type">;
def ASL_AIK_EnumType : I32EnumAttrCase<"EnumType", 1, "enum_type">;

def ASL_ArrayIndexKind : I32EnumAttr<"ArrayIndexKind",
    "ASL array index kind", [ASL_AIK_IntType, ASL_AIK_EnumType]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def ArrayIndexKindAttr
    : EnumAttr<ASL_Dialect, ASL_ArrayIndexKind, "array_index_kind">;

// LDIKind: var, tuple

def ASL_LDI_Var   : I32EnumAttrCase<"Var",   0, "var">;
def ASL_LDI_Tuple : I32EnumAttrCase<"Tuple", 1, "tuple">;

def ASL_LDIKind : I32EnumAttr<"LDIKind",
    "ASL local declaration item kind", [ASL_LDI_Var, ASL_LDI_Tuple]> {
  let cppNamespace = "::slkit::asl";
  let genSpecializedAttr = 0;
}

def LDIKindAttr : EnumAttr<ASL_Dialect, ASL_LDIKind, "ldi_kind">;

#endif // SLKIT_DIALECT_ASL_ASLATTRIBUTES_TD
