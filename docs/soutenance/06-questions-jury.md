# Questions techniques probables du jury

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

Les réponses sont volontairement courtes, mais renvoient au code. Les limites
sont annoncées telles quelles : le jury sanctionne davantage une affirmation non
prouvée qu'un périmètre incomplet assumé.

## Architecture et contrats

**1. Pourquoi séparer `contracts/` des implémentations ?**
Les contrats ne contiennent ni Qt Widgets, ni SQL, ni socket : uniquement des
types, interfaces et doubles de test. L'API, la console, `hotes` et `chacal`
partagent ainsi le même vocabulaire sans dépendre du moteur. Les changements de
contrat sont coordonnés entre Nel et Steve, car ils cassent tous les
consommateurs.

**2. Le moteur réel est-il branché à l'API et à la console ?**
Non. `ICloudEngine` est défini, mais aucun adaptateur réel n'est fourni dans
cette branche. L'API et les tests d'intégration utilisent `FakeCloudEngine` ou un
`TestEngine` local. C'est une limite explicite : les scènes `hotes` prouvent les
composants F1–F4/F11, pas la chaîne API → moteur → console.

**3. Qu'est-ce qu'un « double de test » ici ?**
`FakeCloudEngine` (contrats) et les `TestEngine` des tests API. `SimulatedFleet`
n'est pas un double du moteur : c'est un **monde simulé** qui implémente
`IHostCatalog` ; les règles F3 qui tournent dessus sont le vrai code.

**4. Pourquoi des identifiants de 128 bits fortement typés ?**
`StrongId<Tag>` empêche de confondre `TenantId`, `ResourceId`, `HostId`, etc. à
la compilation. Les identifiants sont injectés par `IIdGenerator`, donc une
graine reproductible peut les générer pour les scènes.

**5. Pourquoi des entiers pour l'argent et les capacités ?**
Aucun flottant ne doit introduire d'arrondi ou d'instabilité dans une décision
ou une facture. `Money`, `Bytes` et `Capacity` sont des `int64` ; les coefficients
de score (0.45/0.35/0.20) sont des flottants d'affichage, jamais de l'argent.

## Isolation et sécurité

**6. Comment garantissez-vous qu'un locataire ne lit pas les ressources d'un autre ?**
Toute requête `ResourceStore` filtre sur `tenant_id` **avant** l'identifiant.
`get`, `list`, `remove`, `place`, `allocateAddress` et les chargements de
déploiement appliquent ce prédicat. Le locataire vient d'`AuthContext`, jamais
d'un paramètre client.

**7. Comment évitez-vous de révéler l'existence d'une ressource étrangère ?**
Une ressource absente et une ressource étrangère renvoient le même
`Error::NotFound`, avec le même détail. La scène 1 le vérifie sur `get` et sur
une allocation dans un réseau étranger.

**8. Un client peut-il choisir son `tenant_id` ?**
Non. Les contrats d'entrée prennent un `AuthContext` produit par l'authentification
de l'API. Le code du moteur ne lit jamais un locataire depuis la charge utile
d'une requête.

**9. Où sont les secrets ?**
Le moteur F1–F4/F11 n'en manipule pas. Les secrets, l'IAM, l'audit et la
facturation sont des services de Nel, dans des bases séparées. Les scènes
n'affichent ni clé ni mot de passe ; les événements sont du JSON sans secret.

**10. Sur Windows, le mode 0600 est-il respecté ?**
Non, et c'est documenté. Qt n'expose pas l'ACL NTFS : les contrôles de
propriétaire/mode POSIX ne peuvent pas être reproduits. La branche
`feat/quality-assurance` ajoute une vérification « fichier régulier, non lien,
taille bornée » et s'appuie sur l'ACL du dossier d'état privé. Ce n'est pas
équivalent à 0600 ; la limite est dans `docs/INSTALL-WINDOWS.md`.

## Placement (F3)

**11. Comment choisissez-vous un hôte ?**
D'abord les contraintes dures (état `Running`, zone, CPU, RAM, stockage,
affinité/anti-affinité). Ensuite la stratégie : `first-fit` prend le premier
éligible ; `weighted-score` note la capacité restante après placement avec
`0.45*cpu + 0.35*ram + 0.20*stockage` et prend le meilleur score.

**12. Pourquoi ces poids ?**
Ils privilégient le CPU, puis la mémoire, puis le stockage, tout en favorisant
un hôte équilibré plutôt qu'un hôte saturé sur une dimension. Les poids sont des
constantes nommées (`WeightedScoreStrategy.cpp`) ; ils ne sont pas configurables
dans cette version.

**13. Comment les égalités sont-elles tranchées ?**
À moins de `1e-9`, les scores sont égaux et l'identifiant d'hôte le plus petit
(`HostId::toString()`) gagne. Le résultat ne dépend donc pas de l'ordre
d'itération.

**14. Le quota est-il vérifié avant ou après le choix d'hôte ?**
Avant. Un `HardLimit` refuse sans consulter la stratégie ; un `SoftLimit` place
et ajoute une note. Une erreur du service de quota est propagée : échec fermé.

**15. Comment empêchez-vous la surallocation pendant une reprise ?**
`Scheduler::replan` maintient un `overlay` de capacité déjà réservée par la
passe. Chaque placement ajoute sa demande à l'overlay, et les vues d'hôtes
soustraient cet overlay avant d'évaluer la capacité. Deux machines ne peuvent
pas réserver deux fois la même capacité. `SimulatedFleet::place` rejette aussi
toute réservation qui dépasse la capacité totale.

**16. Qu'est-ce que la préemption et que peut-elle évincer ?**
Une ressource ne peut être évincée que si l'appelant a mis `allowPreemption`, que
la stratégie n'a trouvé aucun hôte, et que la victime a une priorité
**strictement inférieure** à la demande. Les hôtes refusés pour état, zone ou
affinité sont ignorés, car la préemption ne corrige pas ces causes. Le plan qui
évince le moins de victimes est retenu.

**17. Que se passe-t-il si une demande dépasse tous les hôtes ?**
La stratégie renvoie `placed=false`, avec la liste ordonnée des rejets et une
explication en français. La scène 2 le montre avec `gamma-huge-1` : refus de
capacité, pas de quota.

## Réconciliation et déploiements (F4)

**18. Pourquoi séparer l'état désiré de l'état observé ?**
Le désiré est l'intention (`Running`, nombre d'instances, révision) ; l'observé
est ce que la plateforme constate. La réconciliation compare les deux et produit
un plan. Confondre les deux rendrait toute reprise et tout rollback ambigus.

**19. Qu'est-ce qui rend la réconciliation idempotente ?**
`compareDeployment` est une fonction pure : mêmes entrées, même plan. Un
déploiement convergé renvoie un `Drift` vide, donc un tick supplémentaire ne
crée, ne supprime et ne publie rien. Les réplicas `Pending`/`Creating` occupent
déjà un slot, ce qui évite les doublons pendant le démarrage.

**20. Comment est calculé le surplus à supprimer ?**
On garde les réplicas sains ; les réplicas provisionnés sont supprimés en
priorité, puis les plus anciens. On ne démonte donc pas inutilement un ensemble
sain déjà convergé.

**21. Quand un rollback est-il déclenché ?**
Si un réplica de la nouvelle révision disparaît, si un réplica `Running` de la
nouvelle révision est malsain, ou si une vague dépasse sa deadline de santé
(`creationDelayMs + healthTimeoutMs`). Le contrôleur supprime alors tous les
réplicas de la révision cible, revient à la révision courante et incrémente
`metrics.rollbacks`.

**22. L'autoscaling peut-il osciller ?**
La bande morte `downThreshold < charge < upThreshold` ignore les valeurs
intermédiaires, et un refroidissement global empêche deux actions trop proches.
La scène 4 vérifie 60 %, 95 % pendant le refroidissement, puis 25 % après 60 s.

**23. Le refroidissement est-il par direction ?**
Non : un seul `lastChangeAt` global. C'est plus simple et plus prudent ; une
montée bloque aussi une descente immédiate. Le commentaire d'en-tête mentionne
les deux options, mais l'implémentation est globale.

## Données et persistance

**24. Pourquoi WAL et une connexion par thread ?**
WAL améliore la concurrence lecture/écriture ; une connexion QtSql n'est pas
thread-safe et doit rester dans le thread qui l'a ouverte. Un usage croisé lève
`InternalException`. Les transactions sont courtes et les requêtes préparées.

**25. Comment les migrations sont-elles protégées ?**
Chaque migration a un checksum stocké dans `schema_migrations`. Un checksum
modifié fait échouer le démarrage : on ne peut pas réécrire silencieusement
l'histoire du schéma.

**26. Y a-t-il une transaction globale entre `engine.sqlite`, IAM et l'audit ?**
Non, et ce n'est pas promis. Ce sont des bases distinctes ; le risque de
désynchronisation est documenté dans `docs/DATABASE.md`. Une opération qui doit
être auditée est orchestrée par l'API, pas par une transaction distribuée.

**27. Le contrôleur F4 persiste-t-il ses réplicas ?**
Non. Il travaille en mémoire et publie des événements. La table `deployments`,
`ResourceStore::saveDeployment` et les placements sont testés séparément, mais le
contrôleur n'est pas encore branché dessus. C'est une limite de cette branche.

**28. Les pannes F11 sont-elles écrites dans `chaos_events` ?**
Pas par les scènes. `ChaosGenerator` produit un calendrier en mémoire ;
`ResourceStore::appendEvent` est testée mais n'est pas appelée par la scène 3.

## Preuves et limites

**29. Comment prouvez-vous le déterminisme ?**
Même graine et même inventaire donnent le même calendrier F11 ; deux exécutions
de `hotes` donnent le même transcript et la même empreinte 64 bits. Le test
`hotes.scenes` compare les empreintes ; la graine 7 diverge. Aucun accès à
l'horloge système ni au hasard système n'est fait dans les scènes.

**30. Les tests unitaires prouvent-ils la chaîne complète ?**
Non. `ctest` prouve les composants et leurs intégrations locales (30 tests),
pas le raccordement API/console ni les scènes 5–10. Les doubles de test ne
prouvent jamais le moteur réel.

**31. Où sont les scènes 5 à 10 ?**
Elles ne sont pas implémentées à ce commit. `docs/DEMONSTRATION.md` décrit la
cible, mais le code ne fournit que les scènes 1 à 4. Aucun résultat ne doit être
annoncé pour les autres.

**32. Pourquoi pas de vraies machines virtuelles ?**
Le cahier des charges impose une simulation locale, hors ligne, sans commande
système ni service tiers. Le moteur décide, `hotes` simule le monde observé, et
les capacités sont des entiers.

**33. Quelles sont les limites de performance connues ?**
Le placement parcourt linéairement les hôtes et les ressources d'un hôte ; les
listes sont bornées par `ResourceFilter::limit` (200 par défaut). Aucun benchmark
de charge n'a été produit. Ce n'est pas un ordonnanceur à grande échelle.

**34. Qu'avez-vous vérifié sous Windows ?**
Compilation depuis deux dossiers vierges avec `-Wall -Wextra -Werror`, 30/30
tests, les quatre scènes (98 contrôles), le déterminisme, les entrées invalides,
et les redémarrages d'API. ASan/UBSan/TSan ne sont pas disponibles avec
MinGW/Qt 6.12.1 ; aucun résultat de sanitizer n'est revendiqué sous Windows.
