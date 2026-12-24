;; Cutting stock with object creation.
;;
;; Fragment: STRIPS + inequality, with (i) actions that create SEVERAL
;; objects at once, (ii) created objects that are consumed again (cut,
;; weld and ship delete every fluent atom of a rod, so it becomes a
;; "dead" object), and (iii) created objects built from other created
;; objects to unbounded depth.
;;
;; Rods of a stock length can be bought. A rod can be cut into two new
;; rods whose lengths add up to the original; two different rods can be
;; welded into one new rod. Every order wants one rod of a given length.
;; Buying is expensive, so good plans reuse the offcuts.

(define (domain cutting-stock)
  (:requirements :strips :typing :equality :action-costs)
  (:types rod len order - object)
  (:predicates
    (has-length ?r - rod ?l - len)
    ;; ?a + ?b = ?c, listed once per unordered pair (?a <= ?b)
    (SUM ?a ?b ?c - len)
    (STOCK-LENGTH ?l - len)
    (wants ?o - order ?l - len)
    (fulfilled ?o - order))
  (:functions (total-cost))

  (:action buy-rod
    :parameters (?l - len)
    :precondition (STOCK-LENGTH ?l)
    :effect (and
      (:new (?r - rod) (and (has-length ?r ?l)))
      (increase (total-cost) 6)))

  (:action cut
    :parameters (?r - rod ?l ?a ?b - len)
    :precondition (and (has-length ?r ?l) (SUM ?a ?b ?l))
    :effect (and
      (not (has-length ?r ?l))
      (:new (?r1 ?r2 - rod) (and (has-length ?r1 ?a) (has-length ?r2 ?b)))
      (increase (total-cost) 1)))

  (:action weld
    :parameters (?r1 ?r2 - rod ?a ?b ?l - len)
    :precondition (and (has-length ?r1 ?a) (has-length ?r2 ?b) (SUM ?a ?b ?l)
                       (not (= ?r1 ?r2)))
    :effect (and
      (not (has-length ?r1 ?a))
      (not (has-length ?r2 ?b))
      (:new (?r - rod) (and (has-length ?r ?l)))
      (increase (total-cost) 3)))

  (:action ship
    :parameters (?o - order ?r - rod ?l - len)
    :precondition (and (wants ?o ?l) (has-length ?r ?l))
    :effect (and
      (not (has-length ?r ?l))
      (not (wants ?o ?l))
      (fulfilled ?o)
      (increase (total-cost) 1)))
)
