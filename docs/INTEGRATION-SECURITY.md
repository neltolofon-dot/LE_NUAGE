# Points de coordination — sécurité et moteur

Statut : la frontière API/audit décrite ci-dessous est implémentée et testée
dans F7/F9 ; l'outbox moteur et les quotas restent à coordonner avec Steve.
Il n'existe toujours pas de transaction distribuée. Les contrats publiés
restent inchangés.

## Quotas avant placement

- L'API construit le contexte à partir de l'authentification vérifiée.
- IAM autorise l'action ; cette autorisation ne réserve aucune capacité.
- Le moteur doit vérifier et réserver le quota dur dans la même transaction
  que la création et la réservation de capacité. Un aperçu de placement n'est
  pas une réservation.
- L'usage facturé et les alertes de quota souple sont alimentés par des
  événements identifiés, rejouables et dédupliqués.
- La répartition précise des compteurs et leur interface reste à convenir
  entre Nel et Steve avant intégration F3/F10.

## Mutation, idempotence et audit

Les bases séparées ne garantissent pas une transaction atomique globale.
Ne pas présenter trois écritures successives comme atomiques.

### Frontière API F7 : stratégie conservatrice

L'API réserve durablement une clé `(locataire, clé d'idempotence)` avant toute
création. La réservation comporte l'acteur et une empreinte des paramètres
métier, indépendante du jeton, du nonce et de l'horodatage. Un seul propriétaire
de la réservation peut appeler le moteur. Une nouvelle tentative doit être
réauthentifiée et réautorisée, même si une réponse est déjà enregistrée.

Une réservation inachevée après crash est **incertaine**, pas une invitation à
réexécuter. Elle ne doit jamais expirer automatiquement vers une nouvelle
création. Cette règle évite un doublon mais peut bloquer une opération qui n'a
finalement eu aucun effet. La résolution nécessite une preuve issue du moteur.

L'intention auditée précède l'effet. Le résultat et l'état de livraison de sa
preuve sont persistés dans la base API. Un échec de l'audit après mutation ne
garantit aucun rollback : retourner une indisponibilité, conserver l'état et ne
pas rappeler le moteur. Aucun succès audité ne doit être renvoyé avant livraison
de la preuve correspondante.

États du journal d'idempotence API : `0` = réservation/effet potentiellement
incertain, `2` = résultat connu mais audit de fin non confirmé, `1` = résultat
confirmé et audit livré. Une reprise de `2` peut livrer la preuve puis restituer
le résultat sans réexécuter ; une reprise de `0` reste bloquée. Le rejeu d'un
événement d'audit peut produire plusieurs livraisons : F9 conserve la même
corrélation, sans déduplication globale des livraisons. Aucune garantie « exactement une livraison »
n'est annoncée.

Les requêtes signées et les événements d'audit n'ont pas la même projection :
les premières incluent le jeton pour le lier à la signature ; les seconds
expurgent les champs sensibles **avant** calcul de l'empreinte.

Ces règles ne remplacent pas l'outbox transactionnelle du moteur : la fenêtre
entre mutation moteur et persistance API reste non atomique. Les garanties
effectivement testées sont consignées dans `PROGRESS-NEL.md`.

Direction proposée : une outbox dans la base du propriétaire de la mutation.
La transaction métier contient la mutation, l'identifiant de commande,
l'empreinte de la demande, le résultat et les événements à livrer. Des lecteurs
livrent ces événements vers l'audit et la facturation avec déduplication.
Après incident, relire le résultat de commande plutôt que répéter l'effet.

Un journal d'intention API durable peut précéder la mutation ; les intentions
sans résultat doivent être réconciliées au redémarrage. Tant que la mutation et
sa preuve d'audit ne sont pas réconciliées, ne pas annoncer un succès audité.
Les échecs et refus n'ayant aucune mutation doivent aussi être journalisés.

À valider avant F7/F9 : limites transactionnelles, schéma outbox, reprises
après crash à chaque frontière, saturation et politique de refus lorsque
l'audit est indisponible. Cette note ne modifie pas `ICloudEngine`.

## Aléatoire et authentification

- Générateurs déterministes : uniquement événements et données de simulation.
- Jetons, secrets et capacités d'authentification : OpenSSL CSPRNG.
- Identifiants de session et champs `AuthContext` fournis par un client :
  aucune preuve d'identité à eux seuls.
- Les mécanismes de provisionnement IAM ne doivent jamais être exposés comme
  des routes d'authentification sans vérification de possession préalable.
