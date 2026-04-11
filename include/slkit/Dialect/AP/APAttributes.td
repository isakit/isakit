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

#endif // SLKIT_DIALECT_AP_APATTRIBUTES_TD
