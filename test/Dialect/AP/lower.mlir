// RUN: %sl-opt --ap-lower %s | FileCheck %s

// Stub test: pass is a no-op until reimplemented.
// CHECK-LABEL: func.func @placeholder
func.func @placeholder() {
  return
}
