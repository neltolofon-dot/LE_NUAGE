# Les sept scènes de la simulation

Scénario cible du PDF, pages 13–14. Les scènes 1 à 4 disposent depuis la branche
`feat/cloud-engine` d’un exécutable auto-vérifié, `hotes` (`hotes --scene all --seed N`),
branché sur les composants F1–F4/F11. Un parcours TCP réel et ses tests ont été ajoutés
le 10/12 ; leur portée et leurs résultats exacts figurent dans `PROGRESS-NEL.md`.
Ils ne constituent pas à eux seuls les sept scènes intégrales ni les propriétés
S1–S10. Toutes devront être enchaînables par l’outil
de test et lançables séparément, avec graine et données rejouables. Chaque scène montre
requête/événement, décision expliquée, état et audit.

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

Préparer validation/explanation de politique, refus CIDR, reprise après crash sans double effet, rejet borné sans épuisement, et réponse uniforme pour facture étrangère/inexistante. Ces comportements restent à implémenter et prouver.

## Organisation de soutenance

Prévoir 10 minutes d’oral, 20 de simulation, 15 de questions ; chacun explique toute l’architecture. Préparer deux machines ou un secours avec données rejouables sans réseau, dépendances déjà installées. Tester la chaîne entière sur la machine finale. Ne pas substituer les six tests du socle ou `FakeCloudEngine` aux preuves des scènes et S1–S10.
