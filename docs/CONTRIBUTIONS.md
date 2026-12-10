# Contributions et collaboration

## Répartition stricte

| Responsable | Mission et fichiers/périmètres |
|---|---|
| TOLOFON Nelkaël (Nel) | Architecture, contrats coordonnés ; F5 IAM, F6 analyseur, F7 API, F8 secrets, F9 audit, F10 facturation, F12 console ; Chacal ; intégration sécurité et documentation |
| EDRJOSSE Steve | F1 modèle, F2 réseaux, F3 ordonnanceur, F4 contrôleurs, F11 chaos ; moteur réel et `hotes` ; tests moteur |

`nimbus-core` est une bibliothèque partagée par domaines, pas une autorisation de modifier les fichiers métier de l’autre. Steve ajoute ses sources moteur au CMake en coordination avec Nel. Tout changement de contrat nécessite accord des deux, tests et adaptation des consommateurs.

Le groupe comprend EDRJOSSE Steve, DOVENON Jerry et TOLOFON Nelkaël (liste fournie par le groupe). Les deux périmètres techniques ci-dessus sont documentés ; celui de Jerry reste à confirmer avec lui. Aucun travail technique non attesté ne lui est attribué.

## Branches et intégration

- `main` : socle commun (`1ba85bd5fcbe07d498904d215e57f595ca220b38`), puis
  intégration finale par la PR #3 (merge `62b091c`).
- `feat/security-console` : branche de Nel, fusionnée dans `main` via la PR #3.
- `feat/cloud-engine` : branche de Steve pour moteur et hôtes.

Après disponibilité du dépôt distant et vérification de l’état local : récupérer les nouveautés, créer sa branche depuis le socle validé, travailler par petits commits ciblés. Faire relire les frontières communes avant intégration dans `main`. Ne jamais copier le token dans code, URL versionnée, documentation ou journaux.

Pas de **force-push**, pas de **`reset --hard`**. Ne pas supprimer les changements locaux pour résoudre un conflit ; examiner, sauvegarder explicitement, puis fusionner avec compréhension des deux côtés.

## Reprise et compte rendu

Lire `AGENTS.md`, les contrats, la feuille de route et les éventuels `docs/PROGRESS-*.md`. Vérifier branche et modifications locales avant toute opération ; ne pas supposer qu’une note décrit le code présent. Reprendre à partir du dernier état effectivement vérifié.

La note de progression du responsable doit préciser : objectif, changements par fichier, contrats touchés et accord obtenu, validations avec commandes/résultats, contrôles ignorés, limites, blocages et prochaine étape. Une fonctionnalité reste non implémentée tant qu’elle n’a que des interfaces, placeholders ou doubles de test. Conserver les contributions réelles dans l’historique ; citer les sources/licences et déclarer les outils d’aide dans le rapport.
