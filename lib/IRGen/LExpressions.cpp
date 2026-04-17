#include "IRGenInternals.h"
#include "circt/Dialect/HW/HWTypes.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

static Value toAPBits(OpBuilder &builder, Location loc, Value val) {
  if (isa<ap::BitsType>(val.getType()))
    return val;
  return ap::BitsFromStaticOp::create(builder, loc,
      ap::BitsType::get(builder.getContext()), val);
}

// Inject rhs into old[hi:lo], returning the new full-width value.
// Extracts the upper and lower parts of old around the slice, then
// concatenates upper : rhs : lower.
static Value injectStaticSlice(OpBuilder &builder, Location loc, Value old,
                               Value rhs, int lo, int hi) {
  unsigned totalWidth = cast<IntegerType>(old.getType()).getWidth();
  SmallVector<Value> parts;
  if ((unsigned)(hi + 1) < totalWidth) {
    auto upper = circt::comb::ExtractOp::create(builder,
        loc, builder.getIntegerType(totalWidth - hi - 1), old, hi + 1);
    parts.push_back(upper);
  }
  parts.push_back(rhs);
  if (lo > 0) {
    auto lower = circt::comb::ExtractOp::create(builder,
        loc, builder.getIntegerType(lo), old, 0);
    parts.push_back(lower);
  }
  return circt::comb::ConcatOp::create(builder, loc, parts);
}

LogicalResult IRGen::convertAssign(const LExpr &lexpr, Value rhs,
                                   Location loc) {
  return std::visit(
      [&](const auto &le) -> LogicalResult {
        using T = std::decay_t<decltype(le)>;
        if constexpr (std::is_same_v<T, LEDiscard>) {
          return success();
        } else if constexpr (std::is_same_v<T, LEVar>) {
          auto ref = symbolTable.lookup(le.name);
          if (!ref) {
            // Check if it's a global.
            auto gIt = globalTypes.find(le.name);
            if (gIt != globalTypes.end()) {
              rhs = coerceValue(rhs, gIt->second, loc);
              var::GlobalWriteOp::create(builder,
                  loc, builder.getStringAttr(le.name), rhs);
              return success();
            }
            return emitError(loc) << "undefined variable '" << le.name << "'";
          }
          if (!isa<var::RefType>(ref.getType()))
            return emitError(loc) << "cannot assign to let binding '"
                                  << le.name << "'";
          auto refTy = cast<var::RefType>(ref.getType());
          rhs = coerceValue(rhs, refTy.getInner(), loc);
          var::LocalWriteOp::create(builder, loc, ref, rhs);
          return success();
        } else if constexpr (std::is_same_v<T, LESlice>) {
          // Read-modify-write: read current, splice in rhs, recurse.
          auto oldOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!oldOrErr) {
            llvm::consumeError(oldOrErr.takeError());
            return failure();
          }
          auto old = *oldOrErr;

          if (isa<IntegerType>(old.getType())) {
            // Convert rhs from !ap.bits to static if needed.
            if (isa<ap::BitsType>(rhs.getType())) {
              std::optional<int64_t> sliceW;
              if (le.slices.size() == 1) {
                if (auto *range = std::get_if<SliceRange>(&le.slices[0])) {
                  auto hi = tryEvalConstWidth(*range->hi);
                  auto lo = tryEvalConstWidth(*range->lo);
                  if (hi && lo) sliceW = *hi - *lo + 1;
                } else if (auto *len = std::get_if<SliceLength>(&le.slices[0])) {
                  sliceW = tryEvalConstWidth(*len->length);
                } else if (std::get_if<SliceSingle>(&le.slices[0])) {
                  sliceW = 1;
                }
              }
              if (sliceW && *sliceW > 0)
                rhs = ap::BitsToStaticOp::create(builder, loc,
                    builder.getIntegerType(*sliceW), rhs);
              // If rhs is still ap.bits, convert old to ap.bits and use ap.bits.inject.
              if (isa<ap::BitsType>(rhs.getType())) {
                auto apOld = ap::BitsFromStaticOp::create(builder, loc,
                    ap::BitsType::get(builder.getContext()), old);
                Value offset;
                if (le.slices.size() == 1) {
                  if (auto *len = std::get_if<SliceLength>(&le.slices[0])) {
                    auto startOrErr = convertExpr(*len->start);
                    if (!startOrErr) {
                      llvm::consumeError(startOrErr.takeError());
                      return failure();
                    }
                    offset = *startOrErr;
                  } else if (auto *range = std::get_if<SliceRange>(&le.slices[0])) {
                    auto loOrErr = convertExpr(*range->lo);
                    if (!loOrErr) {
                      llvm::consumeError(loOrErr.takeError());
                      return failure();
                    }
                    offset = *loOrErr;
                  } else if (auto *single = std::get_if<SliceSingle>(&le.slices[0])) {
                    auto idxOrErr = convertExpr(*single->index);
                    if (!idxOrErr) {
                      llvm::consumeError(idxOrErr.takeError());
                      return failure();
                    }
                    offset = *idxOrErr;
                  }
                }
                if (offset) {
                  if (isa<ap::IntType>(offset.getType()))
                    offset = ap::ToIndexOp::create(builder, loc,
                        builder.getIndexType(), offset);
                  auto newVal = ap::BitsInjectOp::create(builder, loc,
                      ap::BitsType::get(builder.getContext()),
                      apOld, offset, rhs);
                  auto staticNew = ap::BitsToStaticOp::create(builder, loc,
                      old.getType(), newVal);
                  return convertAssign(*le.lexpr, staticNew, loc);
                }
                emitWarning(loc) << "unsupported slice assignment";
          return success();
              }
            }
            // Handle single slice for now.
            if (le.slices.size() == 1) {
              if (auto *range = std::get_if<SliceRange>(&le.slices[0])) {
                auto hiOpt = tryEvalConstWidth(*range->hi);
                auto loOpt = tryEvalConstWidth(*range->lo);
                if (hiOpt && loOpt) {
                  int lo = *loOpt;
                  int hi = *hiOpt;
                  auto newVal = injectStaticSlice(builder, loc, old, rhs,
                                                  lo, hi);
                  return convertAssign(*le.lexpr, newVal, loc);
                }
              } else if (auto *len =
                             std::get_if<SliceLength>(&le.slices[0])) {
                auto startOpt = tryEvalConstWidth(*len->start);
                auto lenOpt = tryEvalConstWidth(*len->length);
                if (startOpt && lenOpt) {
                  int lo = *startOpt;
                  int hi = lo + *lenOpt - 1;
                  auto newVal = injectStaticSlice(builder, loc, old, rhs,
                                                  lo, hi);
                  return convertAssign(*le.lexpr, newVal, loc);
                }
              } else if (auto *single =
                             std::get_if<SliceSingle>(&le.slices[0])) {
                auto idxOpt = tryEvalConstWidth(*single->index);
                if (idxOpt) {
                  int lo = *idxOpt;
                  auto newVal = injectStaticSlice(builder, loc, old, rhs,
                                                  lo, lo);
                  return convertAssign(*le.lexpr, newVal, loc);
                }
              }
            }
          }

          // AP bits slice assignment: use ap.bits.inject.
          if (isa<ap::BitsType>(old.getType())) {
            if (le.slices.size() == 1) {
              if (auto *len = std::get_if<SliceLength>(&le.slices[0])) {
                auto startOrErr = convertExpr(*len->start);
                if (!startOrErr) {
                  llvm::consumeError(startOrErr.takeError());
                  return failure();
                }
                Value offset = *startOrErr;
                if (isa<ap::IntType>(offset.getType()))
                  offset = ap::ToIndexOp::create(builder, loc, builder.getIndexType(), offset);
                auto apRhs = rhs;
                if (isa<IntegerType>(rhs.getType()))
                  apRhs = ap::BitsFromStaticOp::create(builder, loc, ap::BitsType::get(builder.getContext()), rhs);
                auto newVal =
                    ap::BitsInjectOp::create(builder, loc, ap::BitsType::get(builder.getContext()), old, offset, apRhs);
                return convertAssign(*le.lexpr, newVal, loc);
              }
            }
          }

          emitWarning(loc) << "unsupported slice assignment";
          return success();
        } else if constexpr (std::is_same_v<T, LESetField>) {
          auto oldOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!oldOrErr) {
            llvm::consumeError(oldOrErr.takeError());
            return failure();
          }
          // Coerce rhs to match the struct field type.
          auto oldStructTy = cast<circt::hw::StructType>((*oldOrErr).getType());
          auto fieldIdx = oldStructTy.getFieldIndex(le.field);
          if (fieldIdx) {
            auto fieldTy = oldStructTy.getElements()[*fieldIdx].type;
            rhs = coerceValue(rhs, fieldTy, loc);
          }
          auto newVal = circt::hw::StructInjectOp::create(builder,
              loc, *oldOrErr, le.field, rhs);
          return convertAssign(*le.lexpr, newVal, loc);
        } else if constexpr (std::is_same_v<T, LESetFields>) {
          auto oldOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!oldOrErr) {
            llvm::consumeError(oldOrErr.takeError());
            return failure();
          }
          auto old = *oldOrErr;
          // Bitvector field assignment: use slices info to inject bits.
          if (isa<IntegerType>(old.getType())) {
            unsigned offset = 0;
            for (unsigned i = 0; i < le.fields.size(); ++i) {
              if (i < le.slices.size()) {
                int lo = le.slices[i].first;
                int w = le.slices[i].second - le.slices[i].first + 1;
                auto part = circt::comb::ExtractOp::create(builder,
                    loc, builder.getIntegerType(w), rhs, offset);
                old = injectStaticSlice(builder, loc, old, part,
                                        lo, lo + w - 1);
                offset += w;
              }
            }
            return convertAssign(*le.lexpr, old, loc);
          }
          // Struct field assignment: extract each field from the rhs tuple
          // and inject into the struct.
          if (auto structTy =
                  dyn_cast<circt::hw::StructType>(old.getType())) {
            // rhs is a tuple struct with fields "0", "1", ...
            for (unsigned i = 0; i < le.fields.size(); ++i) {
              auto elem = circt::hw::StructExtractOp::create(
                  builder, loc, rhs, std::to_string(i));
              auto fieldIdx = structTy.getFieldIndex(le.fields[i]);
              if (fieldIdx) {
                auto fieldTy = structTy.getElements()[*fieldIdx].type;
                Value coerced = coerceValue(elem, fieldTy, loc);
                old = circt::hw::StructInjectOp::create(
                    builder, loc, old, le.fields[i], coerced);
              }
            }
            return convertAssign(*le.lexpr, old, loc);
          }
          return emitError(loc) << "unsupported set_fields assignment";
        } else if constexpr (std::is_same_v<T, LESetArray>) {
          auto oldOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!oldOrErr) {
            llvm::consumeError(oldOrErr.takeError());
            return failure();
          }
          auto idxOrErr = convertExpr(*le.index);
          if (!idxOrErr) {
            llvm::consumeError(idxOrErr.takeError());
            return failure();
          }
          auto idx = *idxOrErr;
          // Convert index to the right width.
          if (isa<ap::IntType>(idx.getType())) {
            auto arrayTy =
                cast<circt::hw::ArrayType>((*oldOrErr).getType());
            unsigned idxWidth =
                llvm::Log2_64_Ceil(arrayTy.getNumElements());
            if (idxWidth == 0) idxWidth = 1;
            idx = ap::TruncIOp::create(builder, 
                loc, builder.getIntegerType(idxWidth), idx);
          }
          // Coerce rhs to match the array element type.
          auto arrTy = cast<circt::hw::ArrayType>((*oldOrErr).getType());
          rhs = coerceValue(rhs, arrTy.getElementType(), loc);
          auto newVal = circt::hw::ArrayInjectOp::create(builder,
              loc, *oldOrErr, idx, rhs);
          return convertAssign(*le.lexpr, newVal, loc);
        } else if constexpr (std::is_same_v<T, LESetEnumArray>) {
          auto oldOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!oldOrErr) {
            llvm::consumeError(oldOrErr.takeError());
            return failure();
          }
          auto idxOrErr = convertExpr(*le.index);
          if (!idxOrErr) {
            llvm::consumeError(idxOrErr.takeError());
            return failure();
          }
          auto arrTy = cast<circt::hw::ArrayType>((*oldOrErr).getType());
          rhs = coerceValue(rhs, arrTy.getElementType(), loc);
          auto newVal = circt::hw::ArrayInjectOp::create(builder,
              loc, *oldOrErr, *idxOrErr, rhs);
          return convertAssign(*le.lexpr, newVal, loc);
        } else if constexpr (std::is_same_v<T, LESetCollectionFields>) {
          auto gIt = globalTypes.find(le.name);
          if (gIt == globalTypes.end())
            return emitError(loc)
                   << "unknown collection '" << le.name << "'";
          auto old = var::GlobalReadOp::create(builder,
              loc, gIt->second, builder.getStringAttr(le.name));
          Value current = old;
          if (le.fields.size() == 1) {
            // Single field: inject directly.
            if (auto structTy =
                    dyn_cast<circt::hw::StructType>(current.getType())) {
              auto fieldIdx = structTy.getFieldIndex(le.fields[0]);
              if (fieldIdx) {
                auto fieldTy = structTy.getElements()[*fieldIdx].type;
                rhs = coerceValue(rhs, fieldTy, loc);
              }
              current = circt::hw::StructInjectOp::create(builder,
                  loc, current, le.fields[0], rhs);
            }
          } else {
            // Multiple fields assigned from a concatenated bitvector.
            // Extract each field's bits from rhs and inject into the struct.
            // The rhs is a bitvector that's the concat of all field values.
            if (auto structTy =
                    dyn_cast<circt::hw::StructType>(current.getType())) {
              unsigned rhsOffset = 0;
              // Fields are assigned MSB-first in the concat.
              // Compute total rhs width first, then extract from MSB down.
              SmallVector<unsigned> fieldWidths;
              for (unsigned i = 0; i < le.fields.size(); ++i) {
                auto fieldIdx = structTy.getFieldIndex(le.fields[i]);
                if (fieldIdx) {
                  auto fieldTy = structTy.getElements()[*fieldIdx].type;
                  if (auto intTy = dyn_cast<IntegerType>(fieldTy))
                    fieldWidths.push_back(intTy.getWidth());
                  else
                    fieldWidths.push_back(1);
                } else {
                  fieldWidths.push_back(1);
                }
              }
              // Coerce rhs to static iN if it's !ap.bits.
              unsigned totalWidth = 0;
              for (unsigned w : fieldWidths)
                totalWidth += w;
              if (isa<ap::BitsType>(rhs.getType()) && totalWidth > 0)
                rhs = coerceValue(rhs, builder.getIntegerType(totalWidth), loc);
              // Extract from rhs (LSB-first extraction).
              for (unsigned i = le.fields.size(); i-- > 0;) {
                unsigned w = fieldWidths[i];
                auto part = circt::comb::ExtractOp::create(builder,
                    loc, builder.getIntegerType(w), rhs, rhsOffset);
                current = circt::hw::StructInjectOp::create(builder,
                    loc, current, le.fields[i], part);
                rhsOffset += w;
              }
            }
          }
          var::GlobalWriteOp::create(builder,
              loc, builder.getStringAttr(le.name), current);
          return success();
        } else if constexpr (std::is_same_v<T, LEDestructuring>) {
          // Tuple destructuring in assignment.
          for (unsigned i = 0; i < le.lexprs.size(); ++i) {
            if (std::holds_alternative<LEDiscard>(le.lexprs[i]->desc))
              continue;
            auto elem = circt::hw::StructExtractOp::create(builder, 
                loc, rhs, std::to_string(i));
            if (failed(convertAssign(*le.lexprs[i], elem, loc)))
              return failure();
          }
          return success();
        } else {
          return emitError(loc) << "unknown l-expression kind";
        }
      },
      lexpr.desc);
}

llvm::Expected<Value> IRGen::convertLExprToValue(const LExpr &lexpr,
                                                 Location loc) {
  return std::visit(
      [&](const auto &le) -> llvm::Expected<Value> {
        using T = std::decay_t<decltype(le)>;
        if constexpr (std::is_same_v<T, LEVar>) {
          auto ref = symbolTable.lookup(le.name);
          if (!ref) {
            // Check globals.
            auto gIt = globalTypes.find(le.name);
            if (gIt != globalTypes.end()) {
              return var::GlobalReadOp::create(builder, loc, gIt->second,
                                             builder.getStringAttr(le.name))
                  .getResult();
            }
            return llvm::make_error<llvm::StringError>(
                "undefined variable '" + le.name + "'",
                llvm::inconvertibleErrorCode());
          }
          if (isa<var::RefType>(ref.getType())) {
            auto refTy = cast<var::RefType>(ref.getType());
            return var::LocalReadOp::create(builder, loc, refTy.getInner(), ref)
                .getResult();
          }
          return ref;
        } else if constexpr (std::is_same_v<T, LESetField>) {
          auto baseOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!baseOrErr)
            return baseOrErr.takeError();
          return circt::hw::StructExtractOp::create(builder, loc, *baseOrErr, le.field)
              .getResult();
        } else if constexpr (std::is_same_v<T, LESetArray>) {
          auto baseOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!baseOrErr)
            return baseOrErr.takeError();
          auto idxOrErr = convertExpr(*le.index);
          if (!idxOrErr)
            return idxOrErr.takeError();
          auto idx = *idxOrErr;
          if (isa<ap::IntType>(idx.getType())) {
            auto arrayTy =
                cast<circt::hw::ArrayType>((*baseOrErr).getType());
            unsigned idxWidth =
                llvm::Log2_64_Ceil(arrayTy.getNumElements());
            if (idxWidth == 0) idxWidth = 1;
            idx = ap::TruncIOp::create(builder, 
                loc, builder.getIntegerType(idxWidth), idx);
          }
          return circt::hw::ArrayGetOp::create(builder, loc, *baseOrErr, idx)
              .getResult();
        } else if constexpr (std::is_same_v<T, LESlice>) {
          auto baseOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!baseOrErr)
            return baseOrErr.takeError();
          auto base = *baseOrErr;
          if (auto intTy = dyn_cast<IntegerType>(base.getType())) {
            if (le.slices.size() == 1) {
              if (auto *range = std::get_if<SliceRange>(&le.slices[0])) {
                auto hiOpt = tryEvalConstWidth(*range->hi);
                auto loOpt = tryEvalConstWidth(*range->lo);
                if (hiOpt && loOpt) {
                  int w = *hiOpt - *loOpt + 1;
                  return circt::comb::ExtractOp::create(builder, 
                          loc, builder.getIntegerType(w), base, *loOpt)
                      .getResult();
                }
              } else if (auto *len =
                             std::get_if<SliceLength>(&le.slices[0])) {
                auto startOpt = tryEvalConstWidth(*len->start);
                auto lenOpt = tryEvalConstWidth(*len->length);
                if (startOpt && lenOpt) {
                  return circt::comb::ExtractOp::create(builder, 
                          loc, builder.getIntegerType(*lenOpt), base,
                          *startOpt)
                      .getResult();
                }
              } else if (auto *single =
                             std::get_if<SliceSingle>(&le.slices[0])) {
                auto idxOpt = tryEvalConstWidth(*single->index);
                if (idxOpt) {
                  return circt::comb::ExtractOp::create(builder, 
                          loc, builder.getI1Type(), base, *idxOpt)
                      .getResult();
                }
              }
            }
          }
          return llvm::make_error<llvm::StringError>(
              "unsupported l-expression slice read",
              llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, LESetCollectionFields>) {
          auto gIt = globalTypes.find(le.name);
          if (gIt == globalTypes.end())
            return llvm::make_error<llvm::StringError>(
                "unknown collection '" + le.name + "'",
                llvm::inconvertibleErrorCode());
          Value val = var::GlobalReadOp::create(builder, loc, gIt->second,
                                                builder.getStringAttr(le.name));
          if (le.fields.size() == 1) {
            return circt::hw::StructExtractOp::create(builder, loc, val,
                                                      le.fields[0])
                .getResult();
          }
          // Multiple fields: extract and concat.
          if (auto structTy = dyn_cast<circt::hw::StructType>(val.getType())) {
            SmallVector<Value> parts;
            for (const auto &field : le.fields)
              parts.push_back(
                  circt::hw::StructExtractOp::create(builder, loc, val, field));
            bool hasAPBits = false;
            for (auto &p : parts)
              if (isa<ap::BitsType>(p.getType())) { hasAPBits = true; break; }
            if (hasAPBits) {
              for (auto &p : parts)
                p = toAPBits(builder, loc, p);
              return ap::BitsConcatOp::create(builder, loc,
                  ap::BitsType::get(builder.getContext()), parts).getResult();
            }
            return circt::comb::ConcatOp::create(builder, loc, parts)
                .getResult();
          }
          return llvm::make_error<llvm::StringError>(
              "unsupported collection field read",
              llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, LESetFields>) {
          // Read the base value, then extract the named fields.
          auto baseOrErr = convertLExprToValue(*le.lexpr, loc);
          if (!baseOrErr)
            return baseOrErr.takeError();
          auto base = *baseOrErr;
          if (auto intTy = dyn_cast<IntegerType>(base.getType())) {
            // Bitfield read: extract bits for each field.
            if (!le.slices.empty()) {
              SmallVector<Value> parts;
              for (unsigned i = 0; i < le.fields.size(); ++i) {
                if (i < le.slices.size()) {
                  int lo = le.slices[i].first;
                  int w = le.slices[i].second - le.slices[i].first + 1;
                  parts.push_back(circt::comb::ExtractOp::create(builder, loc,
                      builder.getIntegerType(w), base, lo));
                }
              }
              if (parts.size() == 1)
                return parts[0];
              return circt::comb::ConcatOp::create(builder, loc, parts)
                  .getResult();
            }
          }
          return llvm::make_error<llvm::StringError>(
              "unsupported set_fields read",
              llvm::inconvertibleErrorCode());
        } else {
          return llvm::make_error<llvm::StringError>(
              "cannot read l-expression", llvm::inconvertibleErrorCode());
        }
      },
      lexpr.desc);
}
