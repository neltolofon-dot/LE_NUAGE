# Dossier technique de soutenance — Nimbus

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

Ce dossier décrit **uniquement ce qui existe dans le code** de la branche
`feat/quality-assurance` (issue de `feat/security-console`, commit de socle
`8d670be6e129fa401748e1cf2cfb093da38b66a4`). Il ne remplace ni
`docs/SOURCE/README.md` (cahier des charges) ni `docs/PROGRESS-STEVE.md`
(journal de progression).

## Périmètre réel

| Élément | État dans cette branche |
|---|---|
| Moteur F1 (ressources, SQLite) | implémenté et testé |
| Moteur F2 (CIDR, IPAM, groupes, appairage) | implémenté et testé |
| Moteur F3 (contraintes, stratégies, ordonnanceur) | implémenté et testé |
| Moteur F4 (réconciliation, autoscaling, rollback) | implémenté et testé |
| F11 (générateur de pannes déterministe) | implémenté et testé |
| `hotes` scènes 1 à 4 | implémentées, auto-vérifiées, exécutées |
| Scènes 5 à 10 | **non implémentées**, non exécutées |
| Raccordement du moteur à `ICloudEngine` (API/console/Chacal) | **non réalisé** ; les clients utilisent un double de test |
| Validation visuelle interactive de la console | non réalisée (démarrage hors écran seulement) |

Les sept scènes du cahier des charges ne sont donc **pas** toutes validées : seules
les quatre premières existent. Aucun document de ce dossier ne présente les
scènes 5 à 10 comme livrées.

## Sommaire

1. [Diagramme de classes du moteur](01-classes-moteur.md)
2. [Diagrammes de séquence : placement, réconciliation, réparation](02-sequences.md)
3. [Schéma SQLite du moteur](03-schema-sqlite.md)
4. [Algorithmes F1, F2, F3, F4 et F11](04-algorithmes.md)
5. [Guide de démonstration des scènes 1 à 4](05-demo-scenes.md)
6. [Questions probables du jury et réponses](06-questions-jury.md)
7. [Rapport des tests et limitations](07-tests-limitations.md)
8. [Contribution précise](08-contribution.md)

## Conventions de lecture

- Les chemins cités sont relatifs à la racine du dépôt.
- « Désiré » désigne `contracts::DesiredState` ; « observé » désigne
  `contracts::ObservedState`. Les deux ne sont jamais fusionnés.
- Les identifiants sont des `StrongId<Tag>` de 128 bits (16 octets), jamais des
  chaînes faisant autorité.
- Les montants et capacités sont entiers : `Money`, `Bytes`, `Capacity`
  (`cpuMilli`, `ramMiB`, `storageMiB`). Aucun flottant ne sert à une décision ou
  à de l'argent.
- Sur Windows, les exécutables sont à la racine du dossier de build ; sur Linux,
  dans les sous-dossiers (`nimbus-api/`, `hotes/`, etc.). Voir
  `docs/INSTALL-WINDOWS.md`.

## Preuves de référence

- `ctest` : **30/30** (Windows 11, Qt 6.12.1 MinGW, GCC 15.1, CMake 3.30.5).
- `hotes --scene all --seed 20261209` : **98 contrôles, 0 échec**, code de
  sortie 0 (34 + 27 + 23 + 14).
- Détail et limites : [07-tests-limitations.md](07-tests-limitations.md).
