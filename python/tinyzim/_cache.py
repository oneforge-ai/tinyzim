from collections import OrderedDict, deque
from threading import Lock

DEFAULT_MAX_SIZE = 64 * 1024 * 1024


class ClusterCache:
    def __init__(self, max_size):
        self._max_size = max_size
        self._size = 0
        self._clusters = OrderedDict()
        self._closed_archives = deque()
        self._lock = Lock()

    @property
    def max_size(self):
        return self._max_size

    @max_size.setter
    def max_size(self, max_size):
        if max_size < 0:
            raise ValueError("the size of the cluster cache must be 0 or more")
        with self._lock:
            self._max_size = max_size
            self._drop_oldest()

    @property
    def size(self):
        with self._lock:
            self._drop_closed_archives()
            return self._size

    def get(self, archive, number):
        with self._lock:
            kept = self._clusters.get((archive, number))
            if kept is None:
                return None
            self._clusters.move_to_end((archive, number))
            return kept[0]

    def put(self, archive, number, blobs, size):
        with self._lock:
            self._drop_closed_archives()
            self._drop((archive, number))
            self._clusters[archive, number] = (blobs, size)
            self._size += size
            self._drop_oldest()

    def forget_archive(self, archive):
        self._closed_archives.append(archive)
        if self._lock.acquire(blocking=False):
            try:
                self._drop_closed_archives()
            finally:
                self._lock.release()

    def _drop(self, key):
        _, size = self._clusters.pop(key, (None, 0))
        self._size -= size

    def _drop_oldest(self):
        while self._size > self._max_size:
            self._drop(next(iter(self._clusters)))

    def _drop_closed_archives(self):
        while self._closed_archives:
            closed = self._closed_archives.popleft()
            for key in [key for key in self._clusters if key[0] == closed]:
                self._drop(key)


clusters = ClusterCache(DEFAULT_MAX_SIZE)
