import Isakit
import TrailingZeros

/-! An effect with a word other than that of the instruction. -/

open Isakit UserState

@[isakit_effect_of] theorem wrong_word (s : State) (e : MemEnv) :
    TrailingZeros.wdac00000 s e 0#32 = TrailingZeros.wdac00000 s e 0#32 := rfl

isakit_effects TrailingZeros
