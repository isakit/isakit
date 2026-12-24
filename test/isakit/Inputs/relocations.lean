import Isakit
import All
import Final

/-! The linker writes the values that the model has for the symbols. -/

def sym : All.Symbols where
  table := 0x432110#64
  near := 0x410400#64
  far := 0x500000#64
  below := 0x3fedc3#64

example : All.program.map (fun x => (x.1, All.link 0x410000#64 sym x.1 x.2)) = Final.program := by
  decide +kernel

example : All.Linked 0x410000#64 sym := by
  constructor <;> unfold Isakit.Fits <;> decide +kernel
