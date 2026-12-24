;; Regression domain for the P2 object-creation options: a rule head with a
;; repeated variable (refl), a precondition with a constant before its
;; variables (kind gold ?a ?l), an irrelevant parameter of a creating
;; schema (?unused) and a goal that needs exactly one created object.
(define (domain oc-p2)
  (:requirements :strips :typing)
  (:types item level metal)
  (:constants gold silver - metal)
  (:predicates
    (eq ?a - item ?b - item)
    (sum ?s - item ?a - item ?b - item)
    (kind ?m - metal ?a - item ?l - level)
    (done ?a - item))

  (:action refl
    :parameters (?a - item)
    :precondition ()
    :effect (eq ?a ?a))

  (:action make-sum
    :parameters (?a - item ?b - item ?unused - item)
    :precondition ()
    :effect (:new (?s - item) (sum ?s ?a ?b)))

  (:action finish
    :parameters (?s - item ?a - item ?b - item ?l - level)
    :precondition (and (sum ?s ?a ?b) (eq ?a ?b) (kind gold ?a ?l))
    :effect (done ?a))
)
