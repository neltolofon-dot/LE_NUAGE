# F4 — Contrôleurs de réconciliation

Propriétaire : EDJROSSE Steve. Boucles idempotentes désiré/observé, déploiements à instances
multiples, mise à l'échelle avec hystérésis, vagues et retour arrière automatique.

- `Reconciler.*` : comparaison pure désiré/observé, écart expliqué (créer, remplacer,
  supprimer), réplicas en création comptés comme déjà placés.
- `Autoscaler.*` : seuils haut/bas, bande morte, refroidissement en millisecondes simulées,
  bornes et pas configurables, décision toujours expliquée.
- `DeploymentController.*` : `reconcile()` idempotent sur `contracts::ISimClock`, remplacement
  des instances perdues ou malsaines, mise à jour progressive par vagues avec surplus, rollback
  automatique sur échec ou perte, arrêt annulant une mise à jour, événements
  `contracts::SimulationEvent` via `IEventSink`, et `snapshot()` pour la console de Nel (F12).
- Tests : `f4.reconciler`, `f4.autoscaler`, `f4.deployment` (QTest, horloge manuelle et
  générateur d'identifiants à graine).

Tout est simulé, local et déterministe : aucun hôte, réseau ou horloge réels.
