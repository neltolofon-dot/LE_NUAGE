# Points de coordination — sécurité et moteur

Statut : propositions à coordonner avec Steve, pas des garanties implémentées.
Les contrats publiés restent inchangés.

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
