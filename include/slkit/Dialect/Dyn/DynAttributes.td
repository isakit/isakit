#ifndef SLKIT_DIALECT_DYN_DYNATTRIBUTES_TD
#define SLKIT_DIALECT_DYN_DYNATTRIBUTES_TD

include "slkit/Dialect/Dyn/DynDialect.td"
include "mlir/IR/EnumAttr.td"

// ICmp predicates (ordering matches comb/arith: signed before unsigned)

def DYN_PRED_EQ  : I64EnumAttrCase<"EQ",  0, "eq">;
def DYN_PRED_NE  : I64EnumAttrCase<"NE",  1, "ne">;
def DYN_PRED_SLT : I64EnumAttrCase<"SLT", 2, "slt">;
def DYN_PRED_SLE : I64EnumAttrCase<"SLE", 3, "sle">;
def DYN_PRED_SGT : I64EnumAttrCase<"SGT", 4, "sgt">;
def DYN_PRED_SGE : I64EnumAttrCase<"SGE", 5, "sge">;
def DYN_PRED_ULT : I64EnumAttrCase<"ULT", 6, "ult">;
def DYN_PRED_ULE : I64EnumAttrCase<"ULE", 7, "ule">;
def DYN_PRED_UGT : I64EnumAttrCase<"UGT", 8, "ugt">;
def DYN_PRED_UGE : I64EnumAttrCase<"UGE", 9, "uge">;

def Dyn_ICmpPredicate : I64EnumAttr<"ICmpPredicate",
    "dyn comparison predicate", [
      DYN_PRED_EQ, DYN_PRED_NE,
      DYN_PRED_SLT, DYN_PRED_SLE, DYN_PRED_SGT, DYN_PRED_SGE,
      DYN_PRED_ULT, DYN_PRED_ULE, DYN_PRED_UGT, DYN_PRED_UGE
    ]> {
  let cppNamespace = "::slkit::dyn";
  let genSpecializedAttr = 0;
}

def ICmpPredicateAttr : EnumAttr<Dyn_Dialect, Dyn_ICmpPredicate, "predicate">;

#endif // SLKIT_DIALECT_DYN_DYNATTRIBUTES_TD
