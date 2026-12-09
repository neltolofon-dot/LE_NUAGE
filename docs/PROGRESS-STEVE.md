# Progression — EDJROSSE Steve

## État courant

- **Branche à créer** : `feat/cloud-engine`, depuis le SHA du socle publié sur `main`.
- **Responsabilités** : F1, F2, F3, F4, F11 et simulateur `hotes`.

## Ce qui est disponible pour toi

Le socle contient les contrats communs (`contracts/include/nimbus/contracts/`) et les
doubles de test. Tu peux commencer immédiatement après le clone :

- `Types.hpp` : `TenantId`, `ProjectId`, `HostId`, `ResourceId`, `Capacity`, états ;
- `Resources.hpp` : `IResource` et les interfaces dérivées (hôte, VM, réseau, volume, déploiement) ;
- `Placement.hpp` : `IPlacementStrategy`, `PlacementDecision`, explications de refus ;
- `Engine.hpp` : `ICloudEngine`, unique point d'entrée pour l'API et la console ;
- `Clock.hpp` : horloge et RNG injectables (reproductibilité) ;
- `TestDoubles.hpp` : `FakeCloudEngine`, données fictives, **jamais une preuve du moteur réel**.

Tes dossiers réservés : `nimbus-core/f1-resources/`, `f2-networks/`, `f3-scheduler/`,
`f4-controllers/`, `f11-chaos/`, `hotes/`. Nel ne les modifiera pas.

## Règles

- Pas de force-push, pas de `reset --hard`, pas de nettoyage destructif.
- Chaque module a son `CMakeLists.txt` ; ajoute tes sources dans `nimbus-core/CMakeLists.txt`
  dans la zone marquée pour toi.
- Connexion SQLite propre à `engine.sqlite` : aucune table partagée avec IAM/audit/facturation.
- Toutes les recherches sont filtrées par `AuthContext::tenant` avant exécution.
- Un locataire ne peut pas détecter l'existence d'une ressource d'un autre locataire :
  `NotFound` uniforme.
- Le PDF est la source de vérité : aucune exigence obligatoire (F1–F4, F11) ne peut être omise.

## Tâches terminées

Aucune (le socle est commun et ne contient aucune implémentation de tes fonctionnalités).

## Problèmes connus

Aucun côté Steve. Le socle compile et ses 6 tests passent.

## Prochaine action précise

Cloner le socle, créer `feat/cloud-engine`, implémenter F1 (modèle polymorphe + persistance
SQLite préparée) avec ses tests, puis F2 CIDR, en commitant par lot fonctionnel.
