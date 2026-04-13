#ifndef SLKIT_DIALECT_AP_APATTRIBUTES_TD
#define SLKIT_DIALECT_AP_APATTRIBUTES_TD

include "slkit/Dialect/AP/APDialect.td"
include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/EnumAttr.td"

// Comparison predicates (shared by cmpi and cmpr)

def AP_PRED_EQ : I64EnumAttrCase<"EQ", 0, "eq">;
def AP_PRED_NE : I64EnumAttrCase<"NE", 1, "ne">;
def AP_PRED_LT : I64EnumAttrCase<"LT", 2, "lt">;
def AP_PRED_LE : I64EnumAttrCase<"LE", 3, "le">;
def AP_PRED_GT : I64EnumAttrCase<"GT", 4, "gt">;
def AP_PRED_GE : I64EnumAttrCase<"GE", 5, "ge">;

def AP_Predicate : I64EnumAttr<"Predicate",
    "AP comparison predicate", [
      AP_PRED_EQ, AP_PRED_NE, AP_PRED_LT, AP_PRED_LE, AP_PRED_GT, AP_PRED_GE
    ]> {
  let cppNamespace = "::slkit::ap";
  let genSpecializedAttr = 0;
}

def PredicateAttr : EnumAttr<AP_Dialect, AP_Predicate, "predicate">;

// Rounding modes for real_to_int

def AP_RM_FLOOR    : I64EnumAttrCase<"Floor",    0, "floor">;
def AP_RM_CEIL     : I64EnumAttrCase<"Ceil",     1, "ceil">;
def AP_RM_TRUNCATE : I64EnumAttrCase<"Truncate", 2, "truncate">;
def AP_RM_NEAREST  : I64EnumAttrCase<"Nearest",  3, "nearest">;

def AP_RoundingMode : I64EnumAttr<"RoundingMode",
    "AP rounding mode", [
      AP_RM_FLOOR, AP_RM_CEIL, AP_RM_TRUNCATE, AP_RM_NEAREST
    ]> {
  let cppNamespace = "::slkit::ap";
  let genSpecializedAttr = 0;
}

def RoundingModeAttr : EnumAttr<AP_Dialect, AP_RoundingMode, "rounding_mode">;

// Rational attribute

class AP_Attr<string name, string attrMnemonic, list<Trait> traits = []>
    : AttrDef<AP_Dialect, name, traits> {
  let mnemonic = attrMnemonic;
}

def AP_RationalAttr : AP_Attr<"Rational", "rational"> {
  let summary = "Exact rational number attribute (numerator/denominator)";
  let description = [{
    Stores an exact rational number as a reduced numerator/denominator pair.
    The denominator is always positive; the sign is in the numerator.
    Both are stored as APInt with minimum significant bits.
  }];
  let parameters = (ins
    APIntParameter<"numerator">:$numerator,
    APIntParameter<"denominator">:$denominator
  );
  let hasCustomAssemblyFormat = 1;
  let genVerifyDecl = 1;
}

def AP_RationalAttrConstraint : Attr<
  CPred<"::llvm::isa<::slkit::ap::RationalAttr>($_self)">,
  "AP rational attribute"> {
  let storageType = [{ ::slkit::ap::RationalAttr }];
  let returnType = [{ ::slkit::ap::RationalAttr }];
  let convertFromStorage = "$_self";
}

// ICmp predicates for bitvector comparison

def AP_ICMP_EQ  : I64EnumAttrCase<"EQ",  0, "eq">;
def AP_ICMP_NE  : I64EnumAttrCase<"NE",  1, "ne">;
def AP_ICMP_SLT : I64EnumAttrCase<"SLT", 2, "slt">;
def AP_ICMP_SLE : I64EnumAttrCase<"SLE", 3, "sle">;
def AP_ICMP_SGT : I64EnumAttrCase<"SGT", 4, "sgt">;
def AP_ICMP_SGE : I64EnumAttrCase<"SGE", 5, "sge">;
def AP_ICMP_ULT : I64EnumAttrCase<"ULT", 6, "ult">;
def AP_ICMP_ULE : I64EnumAttrCase<"ULE", 7, "ule">;
def AP_ICMP_UGT : I64EnumAttrCase<"UGT", 8, "ugt">;
def AP_ICMP_UGE : I64EnumAttrCase<"UGE", 9, "uge">;

def AP_ICmpPredicate : I64EnumAttr<"ICmpPredicate",
    "AP bitvector comparison predicate", [
      AP_ICMP_EQ, AP_ICMP_NE,
      AP_ICMP_SLT, AP_ICMP_SLE, AP_ICMP_SGT, AP_ICMP_SGE,
      AP_ICMP_ULT, AP_ICMP_ULE, AP_ICMP_UGT, AP_ICMP_UGE
    ]> {
  let cppNamespace = "::slkit::ap";
  let genSpecializedAttr = 0;
}

def BitsICmpPredicateAttr : EnumAttr<AP_Dialect, AP_ICmpPredicate, "bits_predicate">;

#endif // SLKIT_DIALECT_AP_APATTRIBUTES_TD
