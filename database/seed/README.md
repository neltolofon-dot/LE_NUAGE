# Données de démonstration

Les locataires, projets, hôtes et machines de la démonstration sont générés de façon
déterministe par `contracts::FakeCloudEngine(seed)` pour les tests, puis par le moteur
réel de Steve pour la soutenance. Aucun secret réel ne figure ici.

Les identifiants de test sont produits par `SeededIdGenerator` : ils sont reproductibles
et servent uniquement aux scénarios locaux. Ne pas les utiliser comme clés de production.
