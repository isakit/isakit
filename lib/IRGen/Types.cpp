#include "IRGenInternals.h"
#include "slkit/Dialect/AP/APAttributes.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/Dialect/LLVMIR/LLVMTypes.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

// Try to evaluate a width expression as a compile-time constant integer.
std::optional<int64_t> IRGen::tryEvalConstWidth(const Expr &expr) {
  if (auto *lit = std::get_if<ELiteral>(&expr.desc)) {
    if (auto *intLit = std::get_if<LitInt>(&lit->value)) {
      std::string cleaned;
      for (char c : intLit->value)
        if (c != '_')
          cleaned += c;
      llvm::StringRef s = cleaned;
      int64_t val;
      bool error;
      if (s.starts_with("0x") || s.starts_with("0X"))
        error = s.substr(2).getAsInteger(16, val);
      else
        error = s.getAsInteger(10, val);
      if (error)
        return std::nullopt;
      return val;
    }
  }
  return std::nullopt;
}

// Check if an expression references any type parameter.
bool IRGen::refsTypeParam(const Expr &expr) {
  return std::visit(
      [&](const auto &e) -> bool {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, EVar>)
          return typeParams.count(e.name);
        else if constexpr (std::is_same_v<T, EBinop>)
          return refsTypeParam(*e.lhs) || refsTypeParam(*e.rhs);
        else if constexpr (std::is_same_v<T, EUnop>)
          return refsTypeParam(*e.expr);
        else if constexpr (std::is_same_v<T, ECond>)
          return refsTypeParam(*e.cond) || refsTypeParam(*e.thenE) ||
                 refsTypeParam(*e.elseE);
        else if constexpr (std::is_same_v<T, ECall>) {
          for (auto &arg : e.call.args)
            if (refsTypeParam(*arg))
              return true;
          for (auto &p : e.call.params)
            if (refsTypeParam(*p))
              return true;
          return false;
        } else
          return false;
      },
      expr.desc);
}

// First pass: register types, globals, and function signatures.

LogicalResult IRGen::registerDecls(const AST &ast) {
  // Pass 1: register types.
  for (const auto &decl : ast) {
    if (auto *td = std::get_if<TypeDecl>(&decl.desc)) {
      if (failed(registerTypeDecl(*td)))
        return failure();
    }
  }

  // Pass 2: register globals.
  for (const auto &decl : ast) {
    if (auto *gs = std::get_if<GlobalStorage>(&decl.desc)) {
      if (failed(registerGlobal(*gs)))
        return failure();
    }
  }

  // Pass 3: register function signatures.
  for (const auto &decl : ast) {
    if (auto *fn = std::get_if<Func>(&decl.desc)) {
      if (failed(registerFunc(*fn)))
        return failure();
    }
  }

  return success();
}

LogicalResult IRGen::registerTypeDecl(const TypeDecl &typeDecl) {
  auto tyOrErr = convertType(*typeDecl.ty);
  if (!tyOrErr) {
    llvm::consumeError(tyOrErr.takeError());
    return failure();
  }
  typeTable[typeDecl.name] = *tyOrErr;

  // For enum types, populate enumTable and labelTable.
  if (auto *enumTy = std::get_if<TEnum>(&typeDecl.ty->desc)) {
    auto *ctx = builder.getContext();
    auto &labels = enumTable[typeDecl.name];
    for (unsigned i = 0; i < enumTy->labels.size(); ++i) {
      labels.push_back(StringAttr::get(ctx, enumTy->labels[i]));
      labelTable[enumTy->labels[i]] = {typeDecl.name, i};
    }
  }

  // For bitvector types with bitfields, populate bitfieldTable.
  if (auto *bitsTy = std::get_if<TBits>(&typeDecl.ty->desc)) {
    if (!bitsTy->fields.empty()) {
      auto &fields = bitfieldTable[typeDecl.name];
      for (const auto &bf : bitsTy->fields) {
        if (bf.kind != BitField::Simple)
          continue;
        // Resolve slices to (lo, width).
        for (const auto &sl : bf.slices) {
          if (auto *range = std::get_if<SliceRange>(&sl)) {
            auto hiOpt = tryEvalConstWidth(*range->hi);
            auto loOpt = tryEvalConstWidth(*range->lo);
            if (hiOpt && loOpt) {
              int lo = *loOpt;
              int w = *hiOpt - *loOpt + 1;
              fields.emplace_back(bf.name, lo, w);
            }
          } else if (auto *single = std::get_if<SliceSingle>(&sl)) {
            auto idxOpt = tryEvalConstWidth(*single->index);
            if (idxOpt)
              fields.emplace_back(bf.name, (int)*idxOpt, 1);
          } else if (auto *len = std::get_if<SliceLength>(&sl)) {
            auto startOpt = tryEvalConstWidth(*len->start);
            auto lenOpt = tryEvalConstWidth(*len->length);
            if (startOpt && lenOpt)
              fields.emplace_back(bf.name, (int)*startOpt, (int)*lenOpt);
          }
        }
      }
    }
  }

  return success();
}

LogicalResult IRGen::registerGlobal(const GlobalStorage &global) {
  if (global.ty) {
    auto tyOrErr = convertType(**global.ty);
    if (!tyOrErr) {
      llvm::consumeError(tyOrErr.takeError());
      return failure();
    }
    globalTypes[global.name] = *tyOrErr;
  } else if (global.initialValue) {
    // Infer type from the initializer expression.
    auto &init = **global.initialValue;
    if (auto *lit = std::get_if<ELiteral>(&init.desc)) {
      if (std::holds_alternative<LitInt>(lit->value))
        globalTypes[global.name] = ap::IntType::get(builder.getContext());
      else if (std::holds_alternative<LitBool>(lit->value))
        globalTypes[global.name] = builder.getI1Type();
      else if (std::holds_alternative<LitReal>(lit->value))
        globalTypes[global.name] = ap::RealType::get(builder.getContext());
      else if (auto *bv = std::get_if<LitBitVector>(&lit->value)) {
        unsigned width = 0;
        for (char c : bv->value)
          if (c == '0' || c == '1')
            width++;
        globalTypes[global.name] = builder.getIntegerType(width);
      }
    }
  }
  return success();
}

LogicalResult IRGen::registerFunc(const Func &func) {
  auto *ctx = builder.getContext();

  if (func.name == "AArch32_ITAdvance")
    llvm::errs() << "DEBUG registerFunc: " << func.name << "\n";

  // Temporarily set typeParams for this function.
  llvm::StringSet<> savedTypeParams;
  std::swap(savedTypeParams, typeParams);
  SmallVector<std::string> paramNames;
  for (const auto &param : func.parameters) {
    typeParams.insert(param.first);
    paramNames.push_back(param.first);
  }

  // Build argument types: type parameters become !ap.int, value args get
  // their converted types.
  SmallVector<Type> argTypes;
  for (const auto &param : func.parameters)
    argTypes.push_back(ap::IntType::get(ctx));

  bool failed = false;
  for (const auto &arg : func.args) {
    auto tyOrErr = convertType(*arg.second);
    if (!tyOrErr) {
      llvm::consumeError(tyOrErr.takeError());
      failed = true;
      break;
    }
    argTypes.push_back(*tyOrErr);
  }

  SmallVector<Type> resultTypes;
  if (!failed && func.returnType) {
    auto retOrErr = convertType(**func.returnType);
    if (!retOrErr) {
      llvm::consumeError(retOrErr.takeError());
      failed = true;
    } else {
      resultTypes.push_back(*retOrErr);
    }
  }

  std::swap(savedTypeParams, typeParams);

  if (failed)
    return success(); // Skip functions with unsupported types.

  auto funcType = FunctionType::get(ctx, argTypes, resultTypes);
  funcSignatures[func.name] = funcType;
  funcTypeParamNames[func.name] = std::move(paramNames);
  return success();
}

// Type conversion.

llvm::Expected<Type> IRGen::convertType(const Ty &ty) {
  auto *ctx = builder.getContext();

  return std::visit(
      [&](const auto &t) -> llvm::Expected<Type> {
        using T = std::decay_t<decltype(t)>;
        if constexpr (std::is_same_v<T, TBool>)
          return builder.getI1Type();
        else if constexpr (std::is_same_v<T, TInt>) {
          return ap::IntType::get(ctx);
        } else if constexpr (std::is_same_v<T, TBits>) {
          auto constWidth = tryEvalConstWidth(*t.width);
          if (constWidth && *constWidth > 0 && *constWidth <= 32768)
            return builder.getIntegerType(*constWidth);
          // If the width expression references a type parameter, use !ap.bits.
          if (refsTypeParam(*t.width))
            return ap::BitsType::get(ctx);
          // Try to evaluate as a constant (e.g., global constant).
          // For now, treat any non-constant width as dynamic.
          return ap::BitsType::get(ctx);
        } else if constexpr (std::is_same_v<T, TReal>) {
          return ap::RealType::get(ctx);
        } else if constexpr (std::is_same_v<T, TString>) {
          return LLVM::LLVMPointerType::get(ctx);
        } else if constexpr (std::is_same_v<T, TEnum>) {
          unsigned count = t.labels.size();
          unsigned bits = count <= 1 ? 1 : llvm::Log2_64_Ceil(count);
          return builder.getIntegerType(bits);
        } else if constexpr (std::is_same_v<T, TTuple>) {
          SmallVector<circt::hw::StructType::FieldInfo> fields;
          for (unsigned i = 0; i < t.types.size(); ++i) {
            auto elemOrErr = convertType(*t.types[i]);
            if (!elemOrErr)
              return elemOrErr.takeError();
            fields.push_back(
                {StringAttr::get(ctx, std::to_string(i)), *elemOrErr});
          }
          return circt::hw::StructType::get(ctx, fields);
        } else if constexpr (std::is_same_v<T, TArray>) {
          return std::visit(
              [&](const auto &idx) -> llvm::Expected<Type> {
                using I = std::decay_t<decltype(idx)>;
                if constexpr (std::is_same_v<I, ArrayLengthExpr>) {
                  auto lenOpt = tryEvalConstWidth(*idx.length);
                  if (!lenOpt)
                    return llvm::make_error<llvm::StringError>(
                        "non-constant array length",
                        llvm::inconvertibleErrorCode());
                  auto elemOrErr = convertType(*t.elementType);
                  if (!elemOrErr)
                    return elemOrErr.takeError();
                  return circt::hw::ArrayType::get(*elemOrErr, *lenOpt);
                } else {
                  // ArrayLengthEnum: size is the label count.
                  auto elemOrErr = convertType(*t.elementType);
                  if (!elemOrErr)
                    return elemOrErr.takeError();
                  return circt::hw::ArrayType::get(*elemOrErr,
                                                   idx.labels.size());
                }
              },
              t.index);
        } else if constexpr (std::is_same_v<T, TRecord> ||
                             std::is_same_v<T, TException> ||
                             std::is_same_v<T, TCollection>) {
          SmallVector<circt::hw::StructType::FieldInfo> fields;
          for (const auto &f : t.fields) {
            auto fTyOrErr = convertType(*f.second);
            if (!fTyOrErr)
              return fTyOrErr.takeError();
            fields.push_back({StringAttr::get(ctx, f.first), *fTyOrErr});
          }
          // Sort fields by name so that the struct type is canonical
          // regardless of field ordering in the AST.
          llvm::sort(fields, [](const auto &a, const auto &b) {
            return a.name.getValue() < b.name.getValue();
          });
          return circt::hw::StructType::get(ctx, fields);
        } else if constexpr (std::is_same_v<T, TNamed>) {
          auto it = typeTable.find(t.name);
          if (it != typeTable.end())
            return it->second;
          return llvm::make_error<llvm::StringError>(
              "unknown type '" + t.name + "'", llvm::inconvertibleErrorCode());
        }
        return llvm::make_error<llvm::StringError>(
            "type conversion not yet implemented",
            llvm::inconvertibleErrorCode());
      },
      ty.desc);
}

Value IRGen::emitBaseValue(Type ty, Location loc, Value dynWidth) {
  auto *ctx = builder.getContext();

  // Static bitvector or boolean (iN).
  if (auto intTy = dyn_cast<IntegerType>(ty)) {
    return arith::ConstantOp::create(builder,
        loc, ty, builder.getIntegerAttr(ty, 0));
  }

  // Arbitrary-precision integer.
  if (isa<ap::IntType>(ty)) {
    auto attr = IntegerAttr::get(IntegerType::get(ctx, 64), 0);
    return ap::ConstantOp::create(builder, loc, ty, attr);
  }

  // Arbitrary-precision real (0/1).
  if (isa<ap::RealType>(ty)) {
    auto rational = ap::makeRationalAttr(ctx, llvm::APInt(1, 0),
                                         llvm::APInt(1, 1));
    return ap::RConstantOp::create(builder, loc, ty, rational);
  }

  // Arbitrary-width bitvector.
  if (isa<ap::BitsType>(ty)) {
    if (dynWidth)
      return ap::BitsZerosOp::create(builder, loc, ty, dynWidth);
    // Without a width, we can't create a zero value. Return a zero-width bv.
    auto zeroWidth = arith::ConstantIndexOp::create(builder, loc, 0);
    return ap::BitsZerosOp::create(builder, loc, ty, zeroWidth);
  }

  // Struct: recursively build base values for each field.
  if (auto structTy = dyn_cast<circt::hw::StructType>(ty)) {
    SmallVector<Value> fieldVals;
    for (const auto &field : structTy.getElements())
      fieldVals.push_back(emitBaseValue(field.type, loc));
    return circt::hw::StructCreateOp::create(builder, loc, structTy, fieldVals);
  }

  // Array: fill with base value of element type.
  if (auto arrayTy = dyn_cast<circt::hw::ArrayType>(ty)) {
    auto elemVal = emitBaseValue(arrayTy.getElementType(), loc);
    SmallVector<Value> elems(arrayTy.getNumElements(), elemVal);
    return circt::hw::ArrayCreateOp::create(builder, loc, elems);
  }

  // Fallback: emit zero for integer types.
  return arith::ConstantOp::create(builder, loc, ty,
                                           builder.getIntegerAttr(ty, 0));
}

Value IRGen::coerceValue(Value val, Type targetTy, Location loc) {
  if (val.getType() == targetTy)
    return val;

  // ap.bits -> iN
  if (isa<IntegerType>(targetTy) && isa<ap::BitsType>(val.getType()))
    return ap::BitsToStaticOp::create(builder, loc, targetTy, val);

  // iN -> ap.bits
  if (isa<ap::BitsType>(targetTy) && isa<IntegerType>(val.getType()))
    return ap::BitsFromStaticOp::create(builder, loc,
        ap::BitsType::get(builder.getContext()), val);

  // Struct: recursively coerce each field.
  auto valStructTy = dyn_cast<circt::hw::StructType>(val.getType());
  auto tgtStructTy = dyn_cast<circt::hw::StructType>(targetTy);
  if (valStructTy && tgtStructTy &&
      valStructTy.getElements().size() == tgtStructTy.getElements().size()) {
    SmallVector<Value> fields;
    auto valFields = valStructTy.getElements();
    auto tgtFields = tgtStructTy.getElements();
    for (unsigned i = 0; i < valFields.size(); ++i) {
      auto extracted = circt::hw::StructExtractOp::create(builder, loc, val,
          valFields[i].name);
      fields.push_back(coerceValue(extracted, tgtFields[i].type, loc));
    }
    return circt::hw::StructCreateOp::create(builder, loc, tgtStructTy, fields);
  }

  // Array: recursively coerce each element.
  auto valArrayTy = dyn_cast<circt::hw::ArrayType>(val.getType());
  auto tgtArrayTy = dyn_cast<circt::hw::ArrayType>(targetTy);
  if (valArrayTy && tgtArrayTy &&
      valArrayTy.getNumElements() == tgtArrayTy.getNumElements() &&
      valArrayTy.getElementType() != tgtArrayTy.getElementType()) {
    SmallVector<Value> elems;
    for (unsigned i = 0; i < valArrayTy.getNumElements(); ++i) {
      auto idx = arith::ConstantOp::create(builder, loc,
          builder.getIntegerType(
              std::max(1u, (unsigned)llvm::Log2_64_Ceil(
                               valArrayTy.getNumElements()))),
          builder.getIntegerAttr(
              builder.getIntegerType(
                  std::max(1u, (unsigned)llvm::Log2_64_Ceil(
                                   valArrayTy.getNumElements()))),
              i));
      auto elem = circt::hw::ArrayGetOp::create(builder, loc, val, idx);
      elems.push_back(coerceValue(elem, tgtArrayTy.getElementType(), loc));
    }
    return circt::hw::ArrayCreateOp::create(builder, loc, elems);
  }

  return val;
}
