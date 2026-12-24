;; Two packages on opposite sides of the headquarters c2 of a line
;; c1 - c2 - c3 - c4 must swap sides. One truck suffices; the optimal plan
;; buys exactly one truck and costs 13:
;; buy (2), move c2-c1, pick p1, move c1-c2-c3-c4 (3), drop p1, pick p2,
;; move c4-c3-c2-c1 (3), drop p2.
(define (problem delivery-creation-01)
  (:domain delivery-creation)
  (:objects c1 c2 c3 c4 - location p1 p2 - package)
  (:init
    (connected c1 c2) (connected c2 c1)
    (connected c2 c3) (connected c3 c2)
    (connected c3 c4) (connected c4 c3)
    (headquarters c2)
    (at p1 c1) (at p2 c4)
    (= (total-cost) 0))
  (:goal (and (at p1 c4) (at p2 c1)))
  (:metric minimize (total-cost)))
