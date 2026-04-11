#ifndef SLKIT_DIALECT_AP_APATTRIBUTES_TD
#define SLKIT_DIALECT_AP_APATTRIBUTES_TD

include "slkit/Dialect/AP/APDialect.td"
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

#endif // SLKIT_DIALECT_AP_APATTRIBUTES_TD
