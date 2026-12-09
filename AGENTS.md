# Règles de développement

## Vérité et reprise

Le cahier des charges prime : voir `docs/SOURCE/README.md`. Lire les contrats avant toute intégration. La branche sécurité contient le socle, F5/F7/F9 et un aperçu graphique connecté ; leur état précis et leurs limites figurent dans `docs/PROGRESS-NEL.md`. F12 complet et les autres fonctionnalités ne doivent pas être présumés livrés. **Interdiction de publier une fonctionnalité non implémentée comme terminée**, ou de présenter un test double comme preuve du moteur réel.

À chaque reprise : lire ce fichier, `docs/ROADMAP.md`, les éventuels `docs/PROGRESS-*.md`, puis examiner la branche et les changements locaux. Si les notes de progression manquent, partir des sources et des résultats effectivement disponibles, sans inventer d’avancement. Consigner ensuite tâches, fichiers, commandes, résultats, limites et prochaine étape dans la note de progression du responsable. Ne jamais effacer le travail d’autrui.

## Responsabilités

- Nel : architecture et contrats coordonnés, F5–F10, F12, API, console et Chacal.
- Steve : F1–F4, F11, moteur réel et `hotes`.
- Toute modification de contrat exige accord Nel/Steve et adaptation coordonnée des consommateurs. Respecter les fichiers de l’autre ; voir `docs/CONTRIBUTIONS.md`.
- Confier les décisions de disposition, style, hiérarchie visuelle, adaptation, animation et ressenti des composants à `@designer`, en donnant le fichier et l’objectif.

## Invariants

- C++17, `-Wall -Wextra`, compilation sans avertissement ; RAII, const-correctness, erreurs traitées.
- Pas de `new/delete` brut applicatif sauf nécessité Qt justifiée par la propriété parent/enfant.
- Argent entier uniquement ; unités, débordements et arrondis contrôlés.
- Refus par défaut ; refus explicite prioritaire ; isolation locataire avant recherche.
- Le locataire vient toujours d’`AuthContext`, jamais d’un paramètre client.
- Secrets fictifs, jamais en clair dans code, journaux, erreurs ou snapshots ; stockage chiffré.
- Entrées réseau, fichiers et saisies hostiles : validation et bornes avant traitement.
- État désiré distinct de l’observé ; réconciliation idempotente.
- Horloge et RNG injectables ; mêmes entrées et graine donnent les mêmes résultats.
- Tout est simulé, local, hors ligne à l’exécution ; aucun appel de commande système ni service tiers pour les ressources cloud.
- Aucun travail long dans le fil GUI ; snapshots par valeur et signaux Qt en connexion mise en file avec objet de contexte.
- Connexions SQLite confinées à leur thread ; transactions courtes, requêtes préparées.

## Git et preuves

À chaque modification livrée : vérifier les changements (compiler/tester si le
code est concerné), effectuer un commit ciblé puis pousser sur
`feat/security-console`. Ne pas laisser une modification terminée uniquement en
local. En cas d'échec de validation ou de push, signaler le blocage sans prétendre
à une publication réussie.

`main` : socle commun publié et vérifié (`1ba85bd5fcbe07d498904d215e57f595ca220b38`). `feat/security-console` en est issue et est publiée ; Steve travaille sur `feat/cloud-engine`. Commits ciblés, revue et intégration explicites ; aucun force-push ou `reset --hard`. Ne jamais versionner secrets, token GitHub, bases personnelles ou PDF sans autorisation.

Le SHA ci-dessus est celui du socle historique, pas une affirmation sur la tête
actuelle de `main`. Fin F9 : `origin/main` est à `1e555e9` (PR moteur de Steve),
récupéré puis fusionné dans la branche sécurité avec validation Linux Debug/ASan
26/26. Les quatre scènes moteur passent, mais leur raccordement à l'API/console
reste distinct ; ne pas le présumer réalisé.

Rapporter exactement les commandes de validation, résultats et contrôles non exécutés. Les six tests du socle ne valident ni F1–F12 ni S1–S10. La validation finale de cette documentation appartient à l’orchestrateur.
