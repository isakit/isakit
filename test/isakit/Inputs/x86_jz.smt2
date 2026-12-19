; JZ rel8 with the trap flag clear branches by its sign-extended displacement
; from the next instruction when ZF is set and falls through otherwise, for a
; canonical target, which a target outside the 48-bit space is not.
(define-fun next () (_ BitVec 64) (bvadd s0.RIP #x0000000000000002))
(define-fun target () (_ BitVec 64) (bvadd next ((_ sign_extend 56) ((_ extract 15 8) enc0))))
(assert (= target ((_ sign_extend 16) ((_ extract 47 0) target))))
(assert (= ((_ extract 8 8) s0.RFLAGS) #b0))
(assert (= s0.Repeat_String_Operation #b0))
(assert (= s0.MSRLIST__In_Process #b0))
(assert (not (and (= outcome1 Outcome.Retired)
                  (= s1.RIP (ite (= ((_ extract 6 6) s0.RFLAGS) #b1)
                                 target
                                 next)))))
(check-sat)
