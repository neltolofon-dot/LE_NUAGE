# Guide de soutenance — Nimbus

## Format et timing

- **Oral** : 10 minutes
- **Simulation** : 20 minutes (sept scènes)
- **Questions** : 15 minutes
- **Préparation** : deux machines ou un secours rejouable hors réseau

## Effectifs

Membres : EDRJOSSE Steve, DOVENON Jerry, TOLOFON Nelkaël.


- **Nel** : architecture, contrats, F5–F10, F12, API, console, Chacal, IAM, audit, coffre, analyseur, facturation, design system
- **Steve** : F1–F4, F11, moteur réel, hotes, CIDR maison, IPAM, groupes stateful, appairage, stratégies, capacités/quotas/priorités, préemption, réconciliation, déploiements, autoscaling, rollout/rollback, événements déterministes
- **Jerry** : membre du groupe ; contribution technique à préciser avec lui. Partie orale proposée : contexte, objectifs et technologies.
- **Outils d'assistance IA** : aide au développement, à l'intégration et à la documentation ; pas un membre du groupe.

## État actuel (10 décembre 2026)

| Configuration | Tests | Résultat | Temps |
|---|---|---|---|
| **Debug** | 44/44 CTest | Sortie 0 | 501,87 s (journal freeze Debug) |
| **ASan** | 44/44 CTest | Sortie 0, fuites détectées | 0 (dossiers vierges `build-freeze-*`, contention machine comprise) |
| **TSan — démonstrations** | 8/8 (inclus dans la suite complète) | Réussis | — |
| **TSan complet** | 44 tests | **38/44**, sortie 8, 6 échecs nommés (voir CONFORMITE-FINALE) | 353,84 s (journal freeze TSan) |

## Sept scènes — résultats

Toutes les sept scènes ont été exécutées avec succès (sortie 0) :

1. **Ouverture** — CIDR, allocation IP, groupes sécurité ✅
2. **Premiers clients** — déploiement concurrent, anti-affinité, refus capacité ✅
3. **Panne** — remplacement hôte/zone, priorité, état clair ✅
4. **Pic de charge** — montée/descente stable, rollback ✅
5. **Laboratoire local** — refus rejeu/signature, absent/étranger ✅
6. **Privilèges** — trois chemins, analyse/simulateur, correction ✅ (hypothétique)
7. **Facture/preuve** — usage réel, recalcul indépendant, ligne localisée ✅

## Réserves à annoncer

- **S10 non validé** : suite TSan complète du freeze : 38/44, 6 échecs. Diagnostics non qualifiés globalement. Les 6 échecs TSan du freeze ont leurs résumés dans des bibliothèques non instrumentées (glib/Qt) mais leurs piles traversent le cycle de vie des threads du projet : ni courses projet démontrées, ni faux positifs démontrés ; aucune suppression appliquée. Un correctif OpenSSL `CryptoThreadScope` est retenu.
- **F12** : arbre hiérarchique et flux dessinés présents ; réserve = arbre reconstruit côté page, éditeur IAM textuel + assistant. Branding/animations conservés.
- **Scène 6** : simulation hypothétique fondée sur graphe réel, sans exploitation opérationnelle ni élévation effective de session. Doit être annoncée.
- **Gabarit/hôte jury** : paramétrables (`--flavor`, `--fault-host`, champs Laboratoire) ; pour la scène 3, un hôte demandé qui n'héberge pas la VM fait échouer la scène explicitement.
- **Livrables** : rapport Word/PDF et PowerPoint préparés séparément ; impression, contribution de Jerry, seconde machine et répétition physique hors réseau à confirmer.
- PR #2 intégrée dans la branche finale au commit `46247b0`. Code du freeze : `b8a3a04` ; la publication sur main ne constitue pas un nouveau test.

## Preuves versionnées

Conservées dans `docs/evidence/final/` :
- Logs complets TSan/ASan/Debug
- Captures Qt hors écran (scènes, topologie, ressources)
- Statuts de contrôle (44/44 Debug, 44/44 ASan)
- Logs de convergence (clean-build, cleanup-*, replay-*)

## Procédure de soutenance

### Avant la salle

1. Cloner le dépôt sur la machine de soutenance
2. Compiler : `cmake --preset debug -DNIMBUS_WERROR=ON && cmake --build --preset debug -j2`
3. Lancer les vérifications : `QT_QPA_PLATFORM=offscreen ctest --test-dir build-debug --output-on-failure`
4. Vérifier le code final : `git merge-base --is-ancestor b8a3a04 HEAD` doit retourner 0
5. Vérifier la publication distante : `git fetch origin && git merge-base --is-ancestor b8a3a04 origin/main` (après fusion sur main)
6. Préparer deux machines ou un secours avec données rejouables (sans réseau)
7. Tester la chaîne entière sur la machine finale

### En salle

1. **Oral (10 min)** : Présenter l'architecture, les responsables par domaine, les réalisations F1–F12 et les réserves S10/F12. Expliquer pourquoi S10 n'est pas validé globalement et ce que les diagnostics TSan ciblés montrent.

2. **Simulation (20 min)** : Exécuter les sept scènes une par une, puis enchaînées. Vérifier que chaque scène donne sortie 0. Montrer les preuves en infobulle dans le Laboratoire. Annoncer la réserve de la scène 6 (hypothétique) et du choix gabarit/hôte.

3. **Questions (15 min)** : Répondre sur les choix de conception, les réserves, l'historique de développement. Citer les reprises et déclarer les outils d'aide employés.

### Avant la soutenance : livrables

- Relire et imprimer le rapport ; préparer le PowerPoint.
- Répéter physiquement hors réseau et préparer une sauvegarde compatible.
- Confirmer les contributions réelles des trois membres.

### Après la soutenance

- Consigner les retours du jury et les pistes d'amélioration.

## Remerciements

Remerciements à l'enseignant ADEBIYI Charbel G. Styv pour le cadrage du projet, et à TOLOFON Nelkaël et EDRJOSSE Steve pour leur coordination technique.

## Clôture

Nimbus démontre qu'un contrôle pédagogique d'Harmattan Cloud peut être implémenté entièrement en local, sans service tiers, avec des ressources simulées, une exécution locale et une démonstration hors ligne. Le code `b8a3a04` (branche `feat/security-console`, fusionné dans `main` par la PR #3, merge `62b091c`) en est l'état audité. Les réserves restantes (S10, F12) sont assumées et annoncées, sans les masquer ni les considérer comme résolues.