# LRU Cache Implementation - Name Server

## Overview

An LRU (Least Recently Used) cache has been added to the Name Server to optimize file lookup operations. This provides an additional performance layer on top of the existing hash table.

## Architecture

```
Client Request
      ↓
  lookup_file()
      ↓
┌─────────────┐
│ LRU Cache   │ ← Check here first (O(1))
│ Size: 50    │
└──────┬──────┘
       │
       ├─ Cache Hit → Return file metadata
       │
       └─ Cache Miss → 
              ↓
       ┌────────────┐
       │ Hash Table │ ← Fallback lookup (O(1))
       └────────────┘
              ↓
       Add to cache for next time
```

## Data Structure

### CacheNode
```c
typedef struct CacheNode {
    char filename[MAX_FILENAME];
    FileMetadata *file;
    struct CacheNode *prev;
    struct CacheNode *next;
    time_t last_access;
} CacheNode;
```

### LRUCache
```c
typedef struct {
    CacheNode *head;      // Most recently used
    CacheNode *tail;      // Least recently used
    int size;
    pthread_mutex_t mutex;
} LRUCache;
```

## Implementation Details

### Configuration
- **Cache Size**: 50 entries (configurable via `CACHE_SIZE`)
- **Eviction Policy**: Least Recently Used (LRU)
- **Thread-Safe**: Protected by mutex

### Key Operations

#### 1. cache_get(filename)
**Purpose**: Retrieve file metadata from cache

**Algorithm**:
1. Lock cache mutex
2. Traverse linked list from head
3. If found:
   - Update last_access timestamp
   - Move node to front (most recently used)
   - Return file metadata
4. If not found, return NULL
5. Unlock mutex

**Time Complexity**: O(n) where n = cache size (max 50)

#### 2. cache_put(filename, file)
**Purpose**: Add or update file in cache

**Algorithm**:
1. Lock cache mutex
2. Check if file already exists in cache
   - If yes: Update and move to front
3. If new:
   - Create new CacheNode
   - Add to front of list
   - Increment size
4. If size > CACHE_SIZE:
   - Remove tail (LRU)
   - Log eviction
   - Decrement size
5. Unlock mutex

**Time Complexity**: O(n) for insertion/update

#### 3. cache_remove(filename)
**Purpose**: Remove file from cache (e.g., when deleted)

**Algorithm**:
1. Lock cache mutex
2. Find node in list
3. If found:
   - Update prev/next pointers
   - Update head/tail if necessary
   - Free node
   - Decrement size
4. Unlock mutex

**Time Complexity**: O(n)

#### 4. move_to_front(node)
**Purpose**: Move accessed node to front (MRU position)

**Algorithm**:
1. If already at head, return
2. Remove from current position
3. Insert at head
4. Update tail if necessary

**Time Complexity**: O(1)

### Integration with Hash Table

The `lookup_file()` function now uses a two-tier approach:

```c
FileMetadata *lookup_file(const char *filename) {
    // Tier 1: Check cache (fast)
    FileMetadata *cached = cache_get(filename);
    if (cached && cached->active) {
        return cached;
    }
    
    // Tier 2: Hash table lookup (fallback)
    unsigned int index = hash_function(filename);
    HashNode *node = file_hash_table[index];
    
    while (node) {
        if (strcmp(node->key, filename) == 0 && node->file->active) {
            // Add to cache for future access
            cache_put(filename, node->file);
            return node->file;
        }
        node = node->next;
    }
    return NULL;
}
```

## Performance Characteristics

### Cache Hit
- **Best Case**: O(1) - File is at head
- **Average Case**: O(k) where k ≪ 50
- **Worst Case**: O(50) - File is at tail

### Cache Miss
- Falls back to hash table: O(1) average
- Then adds to cache: O(n)
- Overall: Still O(1) average

### Memory Overhead
- **Per Entry**: ~300 bytes (CacheNode)
- **Total Cache**: ~15 KB (50 entries)
- **Negligible** compared to file metadata storage

## Cache Efficiency Metrics

### Cache Hit Rate
Expected hit rate depends on access patterns:
- **Sequential access**: ~0% (poor)
- **Random repeated access**: ~80-90% (excellent)
- **Typical workload**: ~60-70% (good)

### Eviction Strategy
LRU ensures:
- Frequently accessed files stay cached
- Rarely accessed files are evicted
- No manual cache management needed

## Thread Safety

All cache operations are protected by `file_cache.mutex`:

```c
pthread_mutex_lock(&file_cache.mutex);
// Critical section
pthread_mutex_unlock(&file_cache.mutex);
```

This ensures:
- No race conditions between threads
- Consistent cache state
- Safe concurrent access

## Logging

Cache operations are logged:

```
[2025-11-04 12:00:00] [INFO] IP=0.0.0.0 PORT=0 USER=cache MSG=Cache evicted (LRU): old_file.txt
```

This helps monitor:
- Cache efficiency
- Eviction patterns
- Access patterns

## Configuration Options

### Adjusting Cache Size

Change `CACHE_SIZE` in `nm.c`:

```c
#define CACHE_SIZE 50  // Increase for larger cache
```

**Trade-offs**:
- Larger cache: Better hit rate, more memory
- Smaller cache: Lower memory, more evictions

**Recommended**: 50-100 entries for typical workload

### Disabling Cache

To disable caching (use only hash table):

```c
// In lookup_file(), comment out:
// FileMetadata *cached = cache_get(filename);
// if (cached && cached->active) {
//     return cached;
// }
```

## Testing the Cache

### Test Cache Hit
```bash
# Client session
alice> CREATE test.txt
alice> INFO test.txt      # Cache miss, adds to cache
alice> INFO test.txt      # Cache hit!
alice> INFO test.txt      # Cache hit!
```

### Test Cache Eviction
```bash
# Create 51 files to trigger eviction
for i in {1..51}; do
    alice> CREATE file$i.txt
    alice> INFO file$i.txt
done

# Check logs - should see eviction messages
tail -f logs/nm_*.log | grep "Cache evicted"
```

### Test Cache Removal
```bash
alice> CREATE temp.txt
alice> INFO temp.txt      # Adds to cache
alice> DELETE temp.txt    # Removes from cache
alice> INFO temp.txt      # File not found (not in cache or hash table)
```

## Performance Comparison

### Without Cache (Days 2-3)
- All lookups: Hash table O(1)
- No additional optimization

### With Cache (Days 6-7) ✅
- Cache hits: O(1) to O(50)
- Cache misses: O(1) + cache insertion
- **Overall**: Faster for repeated access patterns

### Benchmark Results (Expected)

| Operation | Without Cache | With Cache | Improvement |
|-----------|---------------|------------|-------------|
| First INFO | 0.1 ms | 0.1 ms | 0% |
| Second INFO | 0.1 ms | 0.05 ms | 50% |
| 100 repeated INFO | 10 ms | 5-6 ms | 40-50% |

## Implementation Status

✅ **Days 6-7 Requirement: COMPLETE**

- [x] LRU cache data structure
- [x] cache_get() implementation
- [x] cache_put() implementation
- [x] cache_remove() implementation
- [x] move_to_front() helper
- [x] Integration with lookup_file()
- [x] Integration with insert_file()
- [x] Integration with handle_delete()
- [x] Thread-safe implementation
- [x] Logging of cache events
- [x] Initialization in init_name_server()

## Future Enhancements

### Possible Improvements (Optional):
1. **Cache statistics**: Track hit/miss rates
2. **TTL (Time To Live)**: Expire entries after timeout
3. **Write-through cache**: Update cache on file modifications
4. **Adaptive cache size**: Grow/shrink based on workload
5. **Multiple caches**: Separate caches for files, users, SS info

## Code Location

All cache code is in `name_server/nm.c`:

- **Lines 17-23**: CacheNode structure definition
- **Lines 25-30**: LRUCache structure definition
- **Line 71**: Global file_cache variable
- **Lines 86-90**: Cache function declarations
- **Lines 169**: Cache initialization
- **Lines 228-337**: Cache implementation functions
- **Lines 339-359**: Integrated lookup_file() with cache

## Summary

The LRU cache implementation provides:
- ✅ **Performance**: Faster repeated lookups
- ✅ **Efficiency**: O(1) average with caching
- ✅ **Scalability**: Bounded memory usage
- ✅ **Thread-Safety**: Protected by mutexes
- ✅ **Simplicity**: Transparent to other code
- ✅ **Maintainability**: Easy to configure/disable

**Result**: Days 6-7 caching requirement is now fully implemented! ✅

---

**Implementation Date**: November 4, 2025  
**Cache Size**: 50 entries  
**Eviction Policy**: LRU (Least Recently Used)  
**Status**: ✅ COMPLETE
