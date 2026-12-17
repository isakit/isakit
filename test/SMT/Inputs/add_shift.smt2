; ADD (shifted register) with the reserved shift type takes an exception.
(assert (= ((_ extract 23 22) enc0) #b11))
(assert (not (= outcome1 Outcome.Cut_AArch64_TakeException)))
(check-sat)
