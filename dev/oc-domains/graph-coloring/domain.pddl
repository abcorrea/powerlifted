;; Graph colouring where the colours are created objects.
;;
;; Fragment: universally quantified preconditions with negation, a
;; universally quantified goal, and a creating action without parameters
;; and without preconditions (always applicable, all created objects are
;; interchangeable).
;;
;; A vertex may be painted with a colour only if no neighbour has that
;; colour. New colours are expensive, so the plan cost is dominated by the
;; number of colours used. Some vertices may be pre-coloured with colours
;; that exist initially.

(define (domain graph-coloring)
  (:requirements :strips :typing :negative-preconditions
                 :universal-preconditions :disjunctive-preconditions :action-costs)
  (:types vertex color - object)
  (:predicates
    (EDGE ?u ?v - vertex)          ; symmetric
    (colored ?v - vertex ?c - color)
    (painted ?v - vertex)
    (available ?c - color))
  (:functions (total-cost))

  (:action new-color
    :parameters ()
    :precondition (and)
    :effect (and
      (:new (?c - color) (and (available ?c)))
      (increase (total-cost) 10)))

  (:action paint
    :parameters (?v - vertex ?c - color)
    :precondition (and
      (available ?c)
      (not (painted ?v))
      (forall (?u - vertex) (or (not (EDGE ?u ?v)) (not (colored ?u ?c)))))
    :effect (and
      (colored ?v ?c)
      (painted ?v)
      (increase (total-cost) 1)))

  (:action unpaint
    :parameters (?v - vertex ?c - color)
    :precondition (colored ?v ?c)
    :effect (and
      (not (colored ?v ?c))
      (not (painted ?v))
      (increase (total-cost) 1)))
)
