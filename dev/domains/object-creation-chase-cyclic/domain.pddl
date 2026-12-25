;; Chase view of the delete relaxation (dev/oc-chase-notes.md), test 4:
;; Example 1 of Correa (ICAPS 2025), next(y, z) <- next(x, y) with a fresh
;; z: an infinite chase. 'finish' needs a chain of five edges.
(define (domain chase-cyclic)
  (:requirements :strips)
  (:predicates (START ?x) (next ?x ?y) (done) (never))

  (:action extend
    :parameters (?x ?y)
    :precondition (next ?x ?y)
    :effect (:new (?z) (next ?y ?z)))

  (:action finish
    :parameters (?a ?b ?c ?d ?e ?f)
    :precondition (and (START ?a) (next ?a ?b) (next ?b ?c) (next ?c ?d)
                       (next ?d ?e) (next ?e ?f))
    :effect (done)))
