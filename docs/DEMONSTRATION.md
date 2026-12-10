# Les sept scènes de la simulation

Scénario cible du PDF, pages 13–14. Le harnais intégré `nimbus-demonstration`
exécute sept parcours via `IApiClient`, un véritable serveur TCP loopback et les
services Nimbus réels. Lancement individuel et chaîne partagée, graine et
résultats : [FINAL-VALIDATION.md](FINAL-VALIDATION.md).
`hotes` conserve ses quatre scènes moteur indépendantes : ce n'est pas le même
périmètre de preuve. Chaque parcours intégré expose requêtes/entrées expurgées,
décisions, états et audit. Les réserves ci-dessous empêchent de présenter ce
harnais comme la totalité des interactions exigées à la soutenance.

| Scène exacte | Requête / événement | Décision + explication | Effet sur l’état | Trace audit attendue | Critère de réussite |
|---|---|---|---|---|---|
| 1 — L’ouverture de la région | Créer plusieurs locataires, leurs réseaux privés et premières machines | Valider CIDR, allouer IP, appliquer groupes de sécurité ; expliquer tout refus | Ressources isolées et topologie visible dans la console | Créations, validations et décisions reliées à leurs acteurs/locataires | Plages valides, aucune collision, groupes appliqués, topologie fidèle |
| 2 — Les premiers clients | Déploiements simultanés de plusieurs locataires ; le jury propose un gabarit et une contrainte d’anti-affinité | Placement expliqué, quotas appliqués, demande au-delà de capacité refusée avec motif | Placements respectant contraintes, aucune surallocation | Demandes, stratégies, décisions et refus | Gabarit et anti-affinité du jury respectés ; refus de capacité justifié |
| 3 — La panne | Un hôte choisi par le jury tombe, puis une zone entière | Contrôleurs replacent les machines selon priorité, expliquent dégradation/réparation | Console : état dégradé puis réparation ; désiré conservé distinct de l’observé | Pannes, décisions de replacement et transitions | Réparation automatique prioritaire et état clair, sans placement sur zone morte |
| 4 — Le pic de charge | Charge du service monte puis redescend ; mise à jour progressive échoue volontairement | Ajouter/retirer avec hystérésis/refroidissement ; santé en échec impose rollback | Instances ajustées sans oscillation ; ancienne version rétablie | Mesures déclenchantes, scaling, vagues, échec et retour arrière | Montée/descente stables et rollback automatique démontré |
| 5 — Le Chacal tâtonne | Demander ressources étrangères, énumérer identifiants, rejouer requête signée, falsifier signature, utiliser jeton expiré | Toutes tentatives refusées uniformément, comptées et signalées | Aucune ressource étrangère affectée ; compteurs et alertes évoluent | Tentatives reliées à la même origine, sans fuite d’existence ni secret | Refus uniformes et protections effectives, alertes corrélées |
| 6 — L’escalade | Charger politiques fautives contenant trois chemins ; Chacal en exploite un dans la simulation ; appliquer correction | Analyseur explique trois chemins et correction ; simulateur répond « qui peut devenir administrateur ? » avant/après | Escalade uniquement dans fixture volontairement fautive, voie supprimée après correction | Analyses, tentative simulée, changements de politique et décisions | Trois chemins visibles ; exploitation simulée puis suppression de la voie démontrée |
| 7 — La facture et la preuve | Facturer un locataire sur période simulée, recalcul indépendant ; jury falsifie une ligne d’audit | Expliquer lignes/tarifs/arrondis ; vérification détecte chaîne rompue et localise l’entrée | Facture entière vérifiable ; journal déclaré altéré sans masquer la faute | Émission/consultation autorisée de facture et résultat de vérification, sans réécrire la preuve falsifiée | Recalcul exact et première entrée fautive localisée |

## « Préparez-vous au pire »

Le PDF prévoit que le jury puisse :

- écrire une politique et demander ce qu’elle autorise ;
- créer un réseau aux plages chevauchantes ;
- tuer un processus de la plateforme ;
- envoyer une requête démesurée ;
- demander la facture d’un autre locataire.

Validation de politiques, refus CIDR et entrées bornées sont couverts par les
tests spécialisés ; reprise d'idempotence et concurrence par `api.real_tcp`.
`scripts/verify-host-restart.py` vérifie un hôte autonome après SIGKILL. Les
résultats exécutés, pas simplement la présence des scripts, font foi.

## Lancer le parcours intégré

```sh
cmake -S . -B build-final-debug -DCMAKE_BUILD_TYPE=Debug -DNIMBUS_WERROR=ON
cmake --build build-final-debug -j2
./build-final-debug/demonstration/nimbus-demonstration --scene 1 --seed 20261209
./build-final-debug/demonstration/nimbus-demonstration --scene all --seed 20261209
./build-final-debug/demonstration/nimbus-demonstration --scene all --seed 20261209 --summary
python3 scripts/verify-host-restart.py --binary build-final-debug/nimbus-api/nimbus-api-server
```

Remplacer `1` par `1..7`. Code de sortie 0 : contrôles du parcours satisfaits ;
1 : échec ou limite bloquante ; 2 : arguments invalides. `--summary` ne conserve
que graine, résultats et nombre de preuves ; le transcript complet contient des
identifiants IAM, nonces de corrélation et ports volontairement non déterministes,
jamais les clés ou les jetons de session.
Le placement de requêtes concurrentes dépend aussi de leur ordre d'arrivée :
la comparaison de résumés ne prouve pas une identité complète de leurs
placements. Les tests moteur rejouent, eux, des entrées ordonnées et une graine.

Dans la console : **Laboratoire → Parcours de soutenance**, sélectionner une
scène ou toutes, saisir la graine puis **Lancer**. Le worker garde l'interface
réactive ; les preuves détaillées sont accessibles par infobulle.

### Réinitialisation et portée

Chaque invocation possède son répertoire temporaire privé. `runAll` partage
une région pour les sept scènes ; un nouveau lancement repart d'une fixture
neuve. Aucune commande d'effacement ne vise le profil `nimbus-preview` ou une
base choisie par l'utilisateur. Les locataires et permissions initiales sont
provisionnés localement avant l'écoute ; les actions métier des scènes passent
ensuite par TCP signé. La falsification vise une copie jetable reconstruite
depuis de vrais événements, jamais le journal original.

Le parcours automatique n'est **pas** la session active de la console : il
affiche ses snapshots comme preuves dans le Laboratoire, sans remplacer les
données des autres pages. Gabarit, anti-affinité et hôte de panne sont fixés par
la fixture, pas encore choisis interactivement par le jury dans ce parcours.
La scène 6 déroule hypothétiquement un chemin du graphe, corrige réellement les
politiques et revérifie analyse/simulateur ; elle n'exécute pas une exploitation
opérationnelle ni un octroi effectif de droits à une session. Ces distinctions
doivent être annoncées, même si tous les contrôles du harnais sont verts.

## Organisation de soutenance

Prévoir 10 minutes d’oral, 20 de simulation, 15 de questions ; chacun explique toute l’architecture. Préparer deux machines ou un secours avec données rejouables sans réseau, dépendances déjà installées. Tester la chaîne entière sur la machine finale. Ne pas substituer les six tests du socle ou `FakeCloudEngine` aux preuves des scènes et S1–S10.
