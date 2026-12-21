// std::unordered_map as libstdc++ (GCC) builds it, for the few maps whose iteration order the game's results depend on.
// The C++ code walks some unordered_maps and does things in that order (Ecosystem::spawnRegions puts away far regions
// one by one, and their animals' places in the list depend on which goes first). A Dictionary walks in another order,
// so those maps use this one: the same hash (std::hash of an integer is the integer), the same buckets (a prime number
// of them, grown by libstdc++'s _Prime_rehash_policy), and the same singly linked list of nodes that iteration follows
// (a new key goes first in its bucket; a new bucket goes first in the list; a rehash relinks the nodes as libstdc++
// does). Lookups go through a Dictionary on the side. Maps that are only looked up stay Dictionaries.
namespace PolyBrick;

public sealed class StdHashMap<K, V> {
	sealed class Node {
		public Node next;
		public K key;
		public V value;
		public ulong code;
	}

	readonly Func<K, ulong> hash_;
	readonly Dictionary<K, Node> index_;
	readonly Node before_ = new Node();   // _M_before_begin: the node before the first
	Node[] buckets_ = new Node[1];        // each: the node before the bucket's first node, or null
	ulong bucketCount_ = 1;
	ulong nextResize_ = 0;
	const float kMaxLoad = 1.0f;

	public StdHashMap(Func<K, ulong> hash, IEqualityComparer<K> eq = null) {
		hash_ = hash;
		index_ = new Dictionary<K, Node>(eq ?? EqualityComparer<K>.Default);
	}

	public int Count => index_.Count;
	public ulong bucketCount => bucketCount_;
	public bool ContainsKey(K key) => index_.ContainsKey(key);
	public bool TryGetValue(K key, out V value) {
		if (index_.TryGetValue(key, out Node n)) {
			value = n.value;
			return true;
		}
		value = default;
		return false;
	}

	// operator[] for assignment: inserts the key if it's new.
	public V this[K key] {
		get => index_[key].value;
		set {
			if (index_.TryGetValue(key, out Node n)) n.value = value;
			else insert(key, value);
		}
	}
	// emplace / insert: adds the key if it's new (returns false, and changes nothing, if it was there).
	public bool TryAdd(K key, V value) {
		if (index_.ContainsKey(key)) return false;
		insert(key, value);
		return true;
	}

	// Keys and values in iteration order (a copy: the map may change while the caller walks it).
	public List<KeyValuePair<K, V>> items() {
		var l = new List<KeyValuePair<K, V>>(index_.Count);
		for (Node n = before_.next; n != null; n = n.next) l.Add(new KeyValuePair<K, V>(n.key, n.value));
		return l;
	}
	public List<K> keys() {
		var l = new List<K>(index_.Count);
		for (Node n = before_.next; n != null; n = n.next) l.Add(n.key);
		return l;
	}

	// for (it = m.begin(); it != m.end();) it = erase-this-one ? m.erase(it) : next(it): `pred` sees every entry in
	// order (it may do other work as it goes) and says which go.
	public void eraseWhere(Func<K, V, bool> pred) {
		Node prev = before_;
		while (prev.next != null) {
			Node n = prev.next;
			if (pred(n.key, n.value)) unlink(prev, n);
			else prev = n;
		}
	}

	public bool Remove(K key) {
		if (!index_.TryGetValue(key, out Node n)) return false;
		ulong bkt = n.code % bucketCount_;
		Node prev = buckets_[bkt];
		while (prev.next != n) prev = prev.next;
		unlink(prev, n);
		return true;
	}

	// clear(): the nodes go, the buckets stay (as many as before).
	public void Clear() {
		index_.Clear();
		Array.Clear(buckets_);
		before_.next = null;
	}

	ulong bucketOf(Node n) => n.code % bucketCount_;

	void insert(K key, V value) {
		var node = new Node { key = key, value = value, code = hash_(key) };
		var (rehash, n) = needRehash(bucketCount_, (ulong)index_.Count, 1);
		if (rehash) rehashTo(n);
		ulong bkt = node.code % bucketCount_;
		// _M_insert_bucket_begin
		if (buckets_[bkt] != null) {
			node.next = buckets_[bkt].next;
			buckets_[bkt].next = node;
		} else {
			node.next = before_.next;
			before_.next = node;
			if (node.next != null) buckets_[bucketOf(node.next)] = node;
			buckets_[bkt] = before_;
		}
		index_.Add(key, node);
	}

	// _M_erase(bkt, prev, n)
	void unlink(Node prev, Node n) {
		ulong bkt = bucketOf(n);
		if (prev == buckets_[bkt]) {
			// _M_remove_bucket_begin
			Node next = n.next;
			ulong nextBkt = next != null ? bucketOf(next) : 0;
			if (next == null || nextBkt != bkt) {
				if (next != null) buckets_[nextBkt] = buckets_[bkt];
				if (buckets_[bkt] == before_) before_.next = next;
				buckets_[bkt] = null;
			}
		} else if (n.next != null) {
			ulong nextBkt = bucketOf(n.next);
			if (nextBkt != bkt) buckets_[nextBkt] = prev;
		}
		prev.next = n.next;
		index_.Remove(n.key);
	}

	// _M_rehash_aux(n, true_type): unique keys.
	void rehashTo(ulong count) {
		var nb = new Node[count];
		Node p = before_.next;
		before_.next = null;
		ulong bbeginBkt = 0;
		while (p != null) {
			Node next = p.next;
			ulong bkt = p.code % count;
			if (nb[bkt] == null) {
				p.next = before_.next;
				before_.next = p;
				nb[bkt] = before_;
				if (p.next != null) nb[bbeginBkt] = p;
				bbeginBkt = bkt;
			} else {
				p.next = nb[bkt].next;
				nb[bkt].next = p;
			}
			p = next;
		}
		buckets_ = nb;
		bucketCount_ = count;
	}

	// _Prime_rehash_policy::_M_need_rehash
	(bool, ulong) needRehash(ulong nBkt, ulong nElt, ulong nIns) {
		if (nElt + nIns > nextResize_) {
			double minBkts = Math.Max(nElt + nIns, nextResize_ != 0 ? 0UL : 11UL) / (double)kMaxLoad;
			if (minBkts >= nBkt) return (true, nextBkt(Math.Max((ulong)Math.Floor(minBkts) + 1, nBkt * 2)));
			nextResize_ = (ulong)Math.Floor(nBkt * (double)kMaxLoad);
			return (false, 0);
		}
		return (false, 0);
	}

	// _Prime_rehash_policy::_M_next_bkt
	ulong nextBkt(ulong n) {
		if (n < (ulong)StdHash.kFastBkt.Length) {
			if (n == 0) return 1;
			nextResize_ = (ulong)Math.Floor(StdHash.kFastBkt[n] * (double)kMaxLoad);
			return StdHash.kFastBkt[n];
		}
		ulong[] primes = StdHash.kPrimes;
		int last = primes.Length - 1;   // the last prime isn't searched: past the second to last, it's the answer
		int lo = 6, hi = last;          // std::lower_bound(__prime_list + 6, __last_prime, n)
		while (lo < hi) {
			int mid = lo + (hi - lo) / 2;
			if (primes[mid] < n) lo = mid + 1;
			else hi = mid;
		}
		if (lo == last) nextResize_ = ulong.MaxValue;
		else nextResize_ = (ulong)Math.Floor(primes[lo] * (double)kMaxLoad);
		return primes[lo];
	}
}

public static class StdHash {
	// std::hash of an integer is the integer (signed ones sign-extended to size_t).
	public static ulong of(ulong k) => k;
	public static ulong of(long k) => (ulong)k;
	public static ulong of(uint k) => k;
	public static ulong of(int k) => (ulong)(long)k;

	internal static readonly byte[] kFastBkt = { 2, 2, 2, 3, 5, 5, 7, 7, 11, 11, 11, 11, 13, 13 };
	// libstdc++'s __prime_list (64-bit), as its _M_next_bkt returns them.
	internal static readonly ulong[] kPrimes = {
		2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59, 61, 67, 71, 73, 79, 83, 89, 97, 103, 109, 113,
		127, 137, 139, 149, 157, 167, 179, 193, 199, 211, 227, 241, 257, 277, 293, 313, 337, 359, 383, 409, 439, 467, 503,
		541, 577, 619, 661, 709, 761, 823, 887, 953, 1031, 1109, 1193, 1289, 1381, 1493, 1613, 1741, 1879, 2029, 2179,
		2357, 2549, 2753, 2971, 3209, 3469, 3739, 4027, 4349, 4703, 5087, 5503, 5953, 6427, 6949, 7517, 8123, 8783, 9497,
		10273, 11113, 12011, 12983, 14033, 15173, 16411, 17749, 19183, 20753, 22447, 24281, 26267, 28411, 30727, 33223,
		35933, 38873, 42043, 45481, 49201, 53201, 57557, 62233, 67307, 72817, 78779, 85229, 92203, 99733, 107897, 116731,
		126271, 136607, 147793, 159871, 172933, 187091, 202409, 218971, 236897, 256279, 277261, 299951, 324503, 351061,
		379787, 410857, 444487, 480881, 520241, 562841, 608903, 658753, 712697, 771049, 834181, 902483, 976369, 1056323,
		1142821, 1236397, 1337629, 1447153, 1565659, 1693859, 1832561, 1982627, 2144977, 2320627, 2510653, 2716249,
		2938679, 3179303, 3439651, 3721303, 4026031, 4355707, 4712381, 5098259, 5515729, 5967347, 6456007, 6984629,
		7556579, 8175383, 8844859, 9569143, 10352717, 11200489, 12117689, 13109983, 14183539, 15345007, 16601593,
		17961079, 19431899, 21023161, 22744717, 24607243, 26622317, 28802401, 31160981, 33712729, 36473443, 39460231,
		42691603, 46187573, 49969847, 54061849, 58488943, 63278561, 68460391, 74066549, 80131819, 86693767, 93793069,
		101473717, 109783337, 118773397, 128499677, 139022417, 150406843, 162723577, 176048909, 190465427, 206062531,
		222936881, 241193053, 260944219, 282312799, 305431229, 330442829, 357502601, 386778277, 418451333, 452718089,
		489790921, 529899637, 573292817, 620239453, 671030513, 725980837, 785430967, 849749479, 919334987, 994618837,
		1076067617, 1164186217, 1259520799, 1362662261, 1474249943, 1594975441, 1725587117, 1866894511, 2019773507,
		2185171673, 2364114217, 2557710269, 2767159799, 2993761039, 3238918481, 3504151727, 3791104843, 4101556399,
		4294967291, 6442450933, 8589934583, 12884901857, 17179869143, 25769803693, 34359738337, 51539607367,
		68719476731, 103079215087, 137438953447, 206158430123, 274877906899, 412316860387, 549755813881, 824633720731,
		1099511627689, 1649267441579, 2199023255531, 3298534883309, 4398046511093, 6597069766607, 8796093022151,
		13194139533241, 17592186044399, 26388279066581, 35184372088777, 52776558133177, 70368744177643,
		105553116266399, 140737488355213, 211106232532861, 281474976710597, 562949953421231, 1125899906842597,
		2251799813685119, 4503599627370449, 9007199254740881, 18014398509481951, 36028797018963913,
		72057594037927931, 144115188075855859, 288230376151711717, 576460752303423433, 1152921504606846883,
		2305843009213693951, 4611686018427387847, 9223372036854775783, 18446744073709551557
	};
}
