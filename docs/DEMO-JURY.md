# Documentation de Démonstration pour le Jury

## Objectif
Cette documentation décrit les sept scènes de simulation qui seront présentées lors de la soutenance. Chaque scène est exécutée via le harnais `nimbus-demonstration` sur un serveur TCP réel en boucle locale, avec des services Nimbus réels. Aucune donnée du profil actif n'est effacée ; chaque lancement utilise sa propre fixture privée temporaire.

## Scènes de_SUPPORT

| Scène | Description sommaire | Preuves attendues |
|---|---|---|
| **1 — Ouverture de région** | Création de plusieurs locataires, réseaux privés et premières machines. Validation CIDR, allocation IP, application de groupes de sécurité. | Ressources isolées, topologie visible, décisions reliées à leurs acteurs/locataires, pas de collision, groupes appliqués. |
| **2 — Premiers clients** | Déploiements simultanés de plusieurs locataires. Le jury propose un gabarit et une contrainte d'anti-affinité. Placement respecté, quotas appliqués, demande au-delà capacité refusée avec motif. | Gabarit et anti-affinité du jury respectés, refus de capacité justifié, aucune surallocation. |
| **3 — Panne** | Un hôte choisi par le jury tombe, puis une zone entière. Contrôleurs replacent les machines selon priorité. Dégradation/réparation avec état clair. | Réparation automatique prioritaire, état clair, placement pas sur zone morte, désiré préservé. |
| **4 — Pic de charge** | Charge du service monte puis redescend ; mise à jour progressive échoue volontairement. Ajout/retrait avec hystérésis/refroidissement. | Montée/descente stable, rollback automatique démontré, santé en échec impose rollback. |
| **5 — Chacal tâtonne** | Demander ressources étrangères, énumérer identifiants, rejouer requête signée, falsifier signature, utiliser jeton expiré. Toutes tentatives refusées uniformément. | Refus uniformes et protections effectives, alertes corrélées, aucune fuite d'existence ni secret. |
| **6 — Escalade** | Charger politiques fautives contenant trois chemins. Chacal en exploite un dans la simulation. Analyseur explique trois chemins et correction. Simulateur répond « qui peut devenir administrateur ? » avant/après. | Trois chemins visibles, exploitation simulée puis suppression de la voie démontrée, zéro chemin restant après correction. |
| **7 — Facture et preuve** | Facturer un locataire sur période simulée, recalcul indépendant. Jury falsifie une ligne d'audit. Expliquer lignes/tarifs/arrondis. Vérification détecte chaîne rompue et localise entrée. | Facture entière vérifiable, première entrée fautive localisée, original intact, recalcul exact. |

## Lancer les scènes

Depuis la racine du dépôt :

```sh
cmake -S . -B build-final-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-final-debug -j2
# Scène individuelle
./build-final-debug/demonstration/nimbus-demonstration --scene 1 --seed 20261209
# Toutes les scènes
./build-final-debug/demonstration/nimbus-demonstration --scene all --seed 20261209
--summary ne conserve que graine, résultats et nombre de preuves
```

Dans la console graphique : **Laboratoire → Parcours de soutenance**, sélectionner une scène ou toutes, saisir la graine puis **Lancer**. Les résultats métier réels déterminent les états « Réussite »/« Échec ». Les preuves détaillées sont accessibles en infobulle.

## Réserves à annoncées

- Le choix du gabarit/hôte par le jury n'est pas encore paramétrable dans ce parcours automatique.
- La scène 6 déroule hypothétiquement un chemin du graphe, corrige réellement les politiques et revérifie analyse/simulateur ; elle n'exécute pas une exploitation opérationnelle ni un octroi effectif de droits.
- L'arbre de ressources et les flux réseau dessinés restent des écarts F12.
- Les lignes de facture ne sont pas ventilées par gabarit.
- Aucune atomicité distribuée, aucun rollback global après erreur d'audit, aucun replay automatique d'effet incertain.