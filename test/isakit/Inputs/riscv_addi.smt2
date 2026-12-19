; ADDI with rd not x0 retires, writes rs1 plus the sign-extended immediate to
; rd, advances the PC by 4, and writes no other register.
(declare-const i (_ BitVec 5))
(assert (distinct ((_ extract 11 7) enc0) #b00000))
(assert (not (and (= outcome1 Outcome.Retired)
                  (= (s1.reg ((_ extract 11 7) enc0))
                     (bvadd (s0.reg ((_ extract 19 15) enc0))
                            ((_ sign_extend 52) ((_ extract 31 20) enc0))))
                  (= s1.PC (bvadd s0.PC #x0000000000000004))
                  (or (= i ((_ extract 11 7) enc0))
                      (= (s1.reg i) (s0.reg i))))))
(check-sat)
