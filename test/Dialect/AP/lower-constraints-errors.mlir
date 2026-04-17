// RUN: %sl-opt --ap-lower-constraints %s -verify-diagnostics

func.func @mixed(%n: !ap.int) -> !ap.int {
  %c1 = ap.constant 1 : !ap.int
  %c5 = ap.constant 5 : !ap.int
  %c7 = ap.constant 7 : !ap.int
  // expected-error @+1 {{mixed exact values and ranges not supported}}
  %nc = ap.constrain %n, {%c7}, [%c1, %c5] : !ap.int
  return %nc : !ap.int
}
