;; Project staffing with object creation.
;;
;; Fragment: disjunctive preconditions, universally quantified
;; preconditions (implications written as disjunctions), negated preconditions, and two
;; creating actions of different cost for the same type.
;;
;; Tasks require skills and have prerequisite tasks. Workers are hired
;; (created) with one skill, or as expensive generalists who can do any
;; task. A specialist can be trained in further skills. Every piece of
;; work or training uses up one unit of the worker's capacity, so several
;; workers are needed and the plan must trade hiring against training.

(define (domain staffing)
  (:requirements :strips :typing :negative-preconditions :disjunctive-preconditions
                 :universal-preconditions :action-costs)
  (:types task skill worker count - object)
  (:predicates
    (REQUIRES ?t - task ?s - skill)
    (PREREQ ?p ?t - task)          ; ?p must be done before ?t
    (PRED ?k ?j - count)           ; ?j = ?k - 1
    (SPECIALIST-CAPACITY ?k - count)
    (GENERALIST-CAPACITY ?k - count)
    (done ?t - task)
    (has-skill ?w - worker ?s - skill)
    (generalist ?w - worker)
    (capacity ?w - worker ?k - count))
  (:functions (total-cost))

  (:action hire-specialist
    :parameters (?s - skill ?k - count)
    :precondition (SPECIALIST-CAPACITY ?k)
    :effect (and
      (:new (?w - worker) (and (has-skill ?w ?s) (capacity ?w ?k)))
      (increase (total-cost) 5)))

  (:action hire-generalist
    :parameters (?k - count)
    :precondition (GENERALIST-CAPACITY ?k)
    :effect (and
      (:new (?w - worker) (and (generalist ?w) (capacity ?w ?k)))
      (increase (total-cost) 9)))

  (:action train
    :parameters (?w - worker ?s - skill ?k ?j - count)
    :precondition (and
      (not (generalist ?w))
      (not (has-skill ?w ?s))
      (capacity ?w ?k) (PRED ?k ?j))
    :effect (and
      (has-skill ?w ?s)
      (not (capacity ?w ?k)) (capacity ?w ?j)
      (increase (total-cost) 2)))

  (:action do-task
    :parameters (?t - task ?w - worker ?k ?j - count)
    :precondition (and
      (not (done ?t))
      (capacity ?w ?k) (PRED ?k ?j)
      (forall (?p - task) (or (not (PREREQ ?p ?t)) (done ?p)))
      (or (generalist ?w)
          (forall (?s - skill) (or (not (REQUIRES ?t ?s)) (has-skill ?w ?s)))))
    :effect (and
      (done ?t)
      (not (capacity ?w ?k)) (capacity ?w ?j)
      (increase (total-cost) 1)))
)
