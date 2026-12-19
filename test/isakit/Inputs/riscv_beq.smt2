; BEQ at an even PC retires and branches to the PC plus its offset when rs1
; equals rs2, and otherwise advances the PC by 4.
(define-fun offset () (_ BitVec 64)
  ((_ sign_extend 51) (concat ((_ extract 31 31) enc0) ((_ extract 7 7) enc0)
                              ((_ extract 30 25) enc0) ((_ extract 11 8) enc0)
                              #b0)))
(assert (= ((_ extract 0 0) s0.PC) #b0))
(assert (not (and (= outcome1 Outcome.Retired)
                  (= s1.PC (ite (= (s0.reg ((_ extract 19 15) enc0))
                                   (s0.reg ((_ extract 24 20) enc0)))
                                (bvadd s0.PC offset)
                                (bvadd s0.PC #x0000000000000004))))))
(check-sat)
