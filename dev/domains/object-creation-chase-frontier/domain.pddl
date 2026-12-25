;; Chase view of the delete relaxation (dev/oc-chase-notes.md), tests 1 and 2:
;; frontier Skolem terms and head pieces.
;;
;; make: the created box only depends on the item ?x; the stamp ?junk is not
;; in the frontier. Terms over all parameters give one box per (item, stamp),
;; frontier terms one per item.
;;
;; split: creates two boxes in two independent head pieces with frontiers
;; {?y} and {?z}. The consumed box ?b is itself a created object, so terms
;; over all parameters nest without bound (the default falls back to generic
;; constants), while the frontier terms are finite: jointly acyclic, rank 0.
(define (domain chase-frontier)
  (:requirements :strips :typing :action-costs)
  (:types item stamp box)
  (:predicates
    (ready ?x - item)
    (STAMP ?s - stamp)
    (PARTS ?x ?y ?z - item)
    (owned ?b - box ?x - item)
    (packed ?x - item))
  (:functions (total-cost))

  (:action make
    :parameters (?x - item ?junk - stamp)
    :precondition (and (ready ?x) (STAMP ?junk))
    :effect (and
      (not (ready ?x))
      (:new (?o - box) (and (owned ?o ?x)))
      (increase (total-cost) 2)))

  (:action split
    :parameters (?b - box ?x ?y ?z - item)
    :precondition (and (owned ?b ?x) (PARTS ?x ?y ?z))
    :effect (and
      (not (owned ?b ?x))
      (:new (?b1 ?b2 - box) (and (owned ?b1 ?y) (owned ?b2 ?z)))
      (increase (total-cost) 1)))

  (:action pack
    :parameters (?b - box ?x - item)
    :precondition (owned ?b ?x)
    :effect (and (packed ?x) (increase (total-cost) 1))))
