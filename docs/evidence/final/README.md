# Preuves de livraison

Ces fichiers sont produits par les exécutables et tests réels, pas des maquettes.
Voir [la validation finale](../../FINAL-VALIDATION.md) pour les commandes,
les codes de sortie et les limites de chaque preuve.

- `debug-ctest.log` : résultats du dernier CTest Debug complet, incluant les sept
  parcours individuels, la chaîne et les tests GUI.
- `asan-ctest.log`, `tsan-ctest.log` : dernières suites complètes, **avec leurs
  échecs conservés**, pas les anciens passages positifs.
- `asan-deep-scene6.log` : reproduction avec piles détaillées de la fuite du
  générateur aléatoire OpenSSL dans le worker, avant correctif.
- `validation-status.log` : commandes, codes de sortie et durées de ces suites.
- `replay-a.log`, `replay-b.log`, `seed-42.log` : résumés métier ; les deux
  premiers ont été comparés identiques par `cmp` (sortie 0).
- `laboratory-demo.png` : capture Qt du parcours de soutenance après réussite
  réelle de la scène 1 ; graine et premières requêtes expurgées visibles.
- `laboratory-1366x768.png` : capture de la page Laboratoire dans le shell Nimbus
  premium, conservant marque et composants existants.
- `offline-and-restart.log` : interfaces/routes du namespace sans Internet,
  sept scènes et hôte autonome après SIGKILL.
- `offline-gui.log` : parcours GUI réel sous le même type d'isolation réseau.
- `replay-initial-failure.log` : incident de rejeu initial, conservé même si les
  répétitions suivantes sont positives.
- `clean-config.log`, `clean-build.log` : configuration et compilation vierges
  du dernier état des sources, avertissements traités comme erreurs ; c'est le
  seul dossier créé vierge et compilé intégralement (150 commandes).
- `clean-flags-check.txt` : les 150 entrées de `compile_commands.json` portent
  bien `-Wall -Wextra -Werror` (0 manquante).
- `asan-config.log`, `asan-build.log` : configuration ASan et reconstruction
  incrémentale du dernier état, sans avertissement.
- `cleanup-{debug,asan,tsan}-build.log` : recompilation des consommateurs du
  garde OpenSSL dans les trois configurations, sans avertissement.
- `initial-session.log` : première session complète et incidents d'outillage,
  conservés séparément des résultats du dernier état.
- `cleanup-*-tests.log`, `cleanup-tsan-test.log`, `crypto-cleanup-status.txt` :
  contrôles ciblés après nettoyage OpenSSL, TSan toujours en échec.
- `cleanup-deep-scene6-{1,2,3}.log` : trois répétitions du cas de fuite, après
  correctif et sans suppression LSan.

Les captures proviennent de `QWidget::grab()` avec la plateforme Qt `offscreen`.
Elles ne prouvent pas un écran physique, la haute densité ou une répétition avec
le jury. Aucun secret, profil de connexion, base personnelle ou PDF source
n'est distribué ici.
