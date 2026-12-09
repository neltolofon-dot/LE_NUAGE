# Scénarios Harmattan (7 scènes)

Chaque scène est décrite par un fichier JSON d'entrées. **Aucune scène n'est encore implémentée** :
ces fichiers sont la spécification exécutable à alimenter pendant la phase B.

Le moteur de simulation est piloté par une graine (`seed`) et une horloge simulée injectable :
à graine et entrées identiques, la sortie doit être identique.

| Fichier | Scène | Responsable | Statut |
|---|---|---|---|
| `scene1.json` | Ouverture de la région | Steve + Nel | non implémenté |
| `scene2.json` | Premiers clients | Steve | non implémenté |
| `scene3.json` | La panne | Steve | non implémenté |
| `scene4.json` | Pic de charge | Steve | non implémenté |
| `scene5.json` | Le Chacal tâtonne | Nel | non implémenté |
| `scene6.json` | L'escalade | Nel | non implémenté |
| `scene7.json` | Facture et preuve | Nel | non implémenté |

Chaque scène doit afficher : (1) la requête/événement, (2) la décision et son explication,
(3) l'effet sur l'état de la région, (4) la trace dans le journal d'audit.
