# Compte Rendu de Soutenance — Nimbus

## Format et timing

- **Oral** : 10 minutes
- **Simulation** : 20 minutes (sept scènes)
- **Questions** : 15 minutes
- **Préparation** : deux machines ou un secours rejouable hors réseau

## Effectifs

- **Nel** : architecture, contrats, F5–F10, F12, API, console, Chacal, IAM, audit, coffre, analyseur, facturation, design system
- **Steve** : F1–F4, F11, moteur réel, hotes, CIDR maison, IPAM, groupes stateful, appairage, stratégies, capacités/quotas/priorités, préemption, réconciliation, déploiements, autoscaling, rollout/rollback, événements déterministes
- **Orchestrateur** : intégration, validation, publication, Git, documentation finale

## État actuel (10 décembre 2026)

| Configuration | Tests | Résultat | Temps |
|---|---|---|---|
| **Debug** | 44/44 CTest | Sortie 0 | 0 (dossiers vierges `build-freeze-*`, contention machine comprise) |
| **ASan** | 44/44 CTest | Sortie 0, fuites détectées | 0 (dossiers vierges `build-freeze-*`, contention machine comprise) |
| **TSan ciblé** | Scène 1 | 0/1, sortie 8 | 0.26 s |
| **TSan complet** | 44 tests | **38/44**, sortie 8, 6 échecs nommés (voir CONFORMITE-FINALE) | dossiers vierges `build-freeze-*` |

## Sept scènes — résultats

Toutes les sept scènes ont été exécutées avec succès (sortie 0) :

1. **Ouverture** — CIDR, allocation IP, groupes sécurité ✅
2. **Premiers clients** — déploiement concurrent, anti-affinité, refus capacité ✅
3. **Panne** — remplacement hôte/zone, priorité, état clair ✅
4. **Pic de charge** — montée/descente stable, rollback ✅
5. **Laboratoire local** — refus rejeu/signature, absent/étranger ✅
6. **Privilèges** — trois chemins, analyse/simulateur, correction ✅ (hypothétique)
7. **Facture/preuve** — usage réel, recalcul indépendant, ligne localisée ✅

## Réserves à annoncées

- **S10 non validé** : suite TSan complète du freeze : 38/44, 6 échecs. Diagnostics non qualifiés globalement. Les 6 échecs TSan du freeze ont leurs résumés dans des bibliothèques non instrumentées (glib/Qt) mais leurs piles traversent le cycle de vie des threads du projet : ni courses projet démontrées, ni faux positifs démontrés ; aucune suppression appliquée. Un correctif OpenSSL `CryptoThreadScope` est retenu.
- **F12** : arbre hiérarchique et flux dessinés présents ; réserve = arbre reconstruit côté page, éditeur IAM textuel + assistant. Branding/animations conservés.
- **Scène 6** : simulation hypothétique fondée sur graphe réel, sans exploitation opérationnelle ni élévation effective de session. Doit être annoncée.
- **Gabarit/hôte jury** : paramétrables (`--flavor`, `--fault-host`, champs Laboratoire) ; pour la scène 3, un hôte demandé qui n'héberge pas la VM fait échouer la scène explicitement.
- **PDF tiers** : rapport papier, PowerPoint, troisième membre, seconde machine et répétition physique hors réseau restent à établir par le groupe.
- **Aucune fusion vers main** ni la PR #2 n'a été effectuée dans ce lot.

## Preuves versionnées

Conservées dans `docs/evidence/final/` :
- Logs complets TSan/ASan/Debug
- Captures Qt hors écran (scènes, topologie, ressources)
- Statuts de contrôle (44/44 Debug, 44/44 ASan)
- Logs de convergence (clean-build, cleanup-*, replay-*)

## Procédure de soutenance

### Avant la salle

1. Cloner le dépôt sur la machine de soutenance
2. Compiler : `cmake --preset debug -B build-debug && cmake --build --preset debug -j$(nproc)`
3. Lancer les vérifications : `QT_QPA_PLATFORM=offscreen ctest --test-dir build-debug --output-on-failure`
4. Vérifier le code final : `git log --oneline -1` doit afficher `b8a3a04...`
5. Vérifier la publication distante : `git ls-remote origin feat/security-console | grep b8a3a04`
6. Préparer deux machines ou un secours avec données rejouables (sans réseau)
7. Tester la chaîne entière sur la machine finale

### En salle

1. **Oral (10 min)** : Présenter l'architecture, les responsables par domaine, les réalisations F1–F12 et les réserves S10/F12. Expliquer pourquoi S10 n'est pas validé globalement et ce que les diagnostics TSan ciblés montrent.

2. **Simulation (20 min)** : Exécuter les sept scènes une par une, puis enchaînées. Vérifier que chaque scène donne sortie 0. Montrer les preuves en infobulle dans le Laboratoire. Annoncer la réserve de la scène 6 (hypothétique) et du choix gabarit/hôte.

3. **Questions (15 min)** : Répondre sur les choix de conception, les réserves, l'historique de développement. Citer les reprises et déclarer les outils d'aide (rien de réel).

### Après la soutenance

- Compléter les documents papier/PowerPoint tiers
- Établir la répétition physique hors réseau siPossible
- Publier les archives reproductibles
- Consigner les leçons learned

## Remerciements

Remerciements à l'enseignant ADEBIYI Charbel G. Styv pour le cadrage du projet, et à TOLOFON Nelkaël et EDJROSSE Steve pour leur coordination technique.

## Clôture

Nimbus démontre qu'un contrôle pédagogique d'Harmattan Cloud peut être implémenté entièrement en local, sans service tiers, avec des ressources simulées, une exécution locale et une démonstration hors ligne. Le code `b8a3a04` sur `feat/security-console` en est l'état audité à date. Les réserves restantes (S10, F12) sont assumées et annoncées, sans être présentées comme des défauts non résolus mais comme des limites connues du présent lot.