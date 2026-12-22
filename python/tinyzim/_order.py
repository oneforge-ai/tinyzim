from array import array
from collections import Counter

NONE = 0xFFFFFFFF


def cluster_order(store, indexes):
    clusters, targets = _clusters_and_targets(store, indexes)
    for position in range(len(clusters)):
        _take_cluster_of_target(clusters, targets, position)
    return _sorted_by_cluster(clusters, indexes)


def _clusters_and_targets(store, indexes):
    clusters = array("I")
    targets = array("I")
    for index in indexes:
        dirent = store.dirent(index)
        has_content = not dirent.is_redirect and not dirent.is_deprecated
        clusters.append(dirent.cluster if has_content else NONE)
        follows = dirent.is_redirect and dirent.target in indexes
        targets.append(dirent.target - indexes.start if follows else NONE)
    return clusters, targets


def _take_cluster_of_target(clusters, targets, position):
    chain = []
    while targets[position] != NONE:
        chain.append(position)
        target = targets[position]
        targets[position] = NONE
        position = target
    for redirect in chain:
        clusters[redirect] = clusters[position]


def _sorted_by_cluster(clusters, indexes):
    next_place = {}
    place = 0
    for cluster, entries in sorted(Counter(clusters).items()):
        next_place[cluster] = place
        place += entries
    order = array("I", [0]) * len(clusters)
    for position, cluster in enumerate(clusters):
        order[next_place[cluster]] = indexes[position]
        next_place[cluster] += 1
    return order
