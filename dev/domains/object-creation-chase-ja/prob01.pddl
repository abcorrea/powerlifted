;; Optimal (unit costs): build-train at p1, load wood, move to p2, unload: 4.
;; Iron at both places: one train term per place with frontier terms, one
;; per (place, level) = 4 over all parameters.
(define (problem chase-ja-01)
  (:domain chase-ja)
  (:objects p1 p2 - place n0 n1 - level)
  (:init
    (CONNECTED p1 p2) (CONNECTED p2 p1)
    (LEVEL n0) (LEVEL n1)
    (holds p1 iron) (holds p2 iron) (holds p1 wood))
  (:goal (holds p2 wood)))
