#include "slkit/Dialect/AP/APTypes.h"
#include "slkit/Dialect/AP/APDialect.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"

using namespace mlir;

// IntType: !ap.int, !ap.int<8>, !ap.int<0 to 255>, !ap.int<0 to 7, 16 to 23>
//
// The constraint bounds are stored as a flat array of [lo, hi] pairs.
// An empty array means unconstrained.

mlir::Type slkit::ap::IntType::parse(AsmParser &parser) {
  auto loc = parser.getCurrentLocation();

  // Check for parameterless form: !ap.int
  if (parser.parseOptionalLess())
    return get(parser.getContext(), ArrayRef<int64_t>());

  SmallVector<int64_t> bounds;
  bool overflow = false;
  if (parser.parseCommaSeparatedList([&]() -> ParseResult {
        // Parse as arbitrary-precision to accept any integer literal.
        bool negative = succeeded(parser.parseOptionalMinus());
        APInt raw;
        if (failed(*parser.parseOptionalInteger(raw)))
          return failure();
        if (negative) {
          raw = raw.zext(raw.getBitWidth() + 1);
          raw.negate();
          raw = raw.trunc(raw.getSignificantBits());
        }

        int64_t lo;
        if (raw.getSignificantBits() > 64)
          overflow = true;
        else
          lo = raw.getSExtValue();

        // Check for range: lo to hi
        if (succeeded(parser.parseOptionalKeyword("to"))) {
          negative = succeeded(parser.parseOptionalMinus());
          if (failed(*parser.parseOptionalInteger(raw)))
            return failure();
          if (negative) {
            raw = raw.zext(raw.getBitWidth() + 1);
            raw.negate();
            raw = raw.trunc(raw.getSignificantBits());
          }

          int64_t hi;
          if (raw.getSignificantBits() > 64)
            overflow = true;
          else
            hi = raw.getSExtValue();

          if (!overflow) {
            bounds.push_back(lo);
            bounds.push_back(hi);
          }
        } else {
          if (!overflow) {
            bounds.push_back(lo);
            bounds.push_back(lo);
          }
        }
        return success();
      }))
    return {};

  if (parser.parseGreater())
    return {};

  // Drop constraints entirely if any bound exceeds int64_t range.
  if (overflow)
    return get(parser.getContext(), ArrayRef<int64_t>());

  return getChecked([&] { return parser.emitError(loc); },
                    parser.getContext(), ArrayRef<int64_t>(bounds));
}

void slkit::ap::IntType::print(AsmPrinter &printer) const {
  ArrayRef<int64_t> bounds = getConstraintBounds();
  if (bounds.empty())
    return;

  printer << '<';
  for (size_t i = 0; i < bounds.size(); i += 2) {
    if (i > 0)
      printer << ", ";
    int64_t lo = bounds[i];
    int64_t hi = bounds[i + 1];
    if (lo == hi) {
      printer << lo;
    } else {
      printer << lo << " to " << hi;
    }
  }
  printer << '>';
}

LogicalResult slkit::ap::IntType::verify(
    function_ref<InFlightDiagnostic()> emitError,
    ArrayRef<int64_t> constraintBounds) {
  if (constraintBounds.size() % 2 != 0)
    return emitError() << "constraint bounds must have even length (lo/hi pairs)";

  for (size_t i = 0; i < constraintBounds.size(); i += 2) {
    if (constraintBounds[i] > constraintBounds[i + 1])
      return emitError() << "constraint range lo (" << constraintBounds[i]
                         << ") must be <= hi (" << constraintBounds[i + 1]
                         << ")";
    // Check sorted and non-overlapping.
    if (i >= 2 && constraintBounds[i] <= constraintBounds[i - 1])
      return emitError() << "constraint ranges must be sorted and "
                            "non-overlapping";
  }
  return success();
}
