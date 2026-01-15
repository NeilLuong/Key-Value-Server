#include <stdlib.h>
#include "hash_table.h"

static void h_init(HTab *htab, size_t size)
{
    htab->tab = (HNode **)calloc(size, sizeof(HNode *));
    htab->mask = size - 1;
    htab->size = 0;
}

static void h_insert(HTab *htab, HNode *node)
{
    size_t pos = node->hcode & htab->mask;
    HNode *head = htab->tab[pos];
    node->next = head;
    htab->tab[pos] = node;
    htab->size += 1;
}

static HNode **h_lookup(HTab *htab, HNode *key, bool (*eq)(HNode *, HNode *))
{
    if (!htab->tab)
    {
        return NULL;
    }

    HNode **currentNode = &htab->tab[key->hcode & htab->mask];
    while (*currentNode != NULL)
    {
        HNode *n = *currentNode;
        if (n->hcode == key->hcode && eq(n, key))
        {
            return currentNode;
        }
        currentNode = &n->next;
    }

    return NULL;
}

static HNode *h_detach(HTab *htab, HNode **from)
{
    HNode *p = *from;
    *from = p->next;
    htab->size--;
    return p;
}

const size_t k_rehashing_work = 128;

static void hm_help_rehashing(HMap *hmap)
{
    int work_done_count = 0;

    while (work_done_count < (int)k_rehashing_work && hmap->older.size > 0)
    {
        HNode **curr_buck = &hmap->older.tab[hmap->migrate_pos];
        if (*curr_buck == NULL)
        {
            hmap->migrate_pos++;
            continue;
        }

        HNode *removed_node = h_detach(&hmap->older, curr_buck);
        h_insert(&hmap->newer, removed_node);
        work_done_count++;
    }

    if (hmap->older.size == 0)
    {
        free(hmap->older.tab);
        hmap->older = HTab{};
    }
}

static void hm_trigger_rehashing(HMap *hmap)
{
    hmap->older = hmap->newer;
    h_init(&hmap->newer, (hmap->older.mask + 1) * 2);
    hmap->migrate_pos = 0;
}

HNode *hm_lookup(HMap *hmap, HNode *key, bool (*eq)(HNode *, HNode *))
{
    hm_help_rehashing(hmap);

    HNode **found = h_lookup(&hmap->newer, key, eq);
    if (found == NULL)
    {
        found = h_lookup(&hmap->older, key, eq);
    }

    if (found == NULL)
    {
        return NULL;
    }

    return *found;
}

const size_t k_max_load_factor = 8;

void hm_insert(HMap *hmap, HNode *node)
{
    if (hmap->newer.tab == NULL)
    {
        h_init(&hmap->newer, 4);
    }

    h_insert(&hmap->newer, node);

    if (hmap->newer.size >= k_max_load_factor * (hmap->newer.mask + 1))
    {
        hm_trigger_rehashing(hmap);
    }

    hm_help_rehashing(hmap);
}

HNode *hm_delete(HMap *hmap, HNode *key, bool (*eq)(HNode *, HNode *))
{
    hm_help_rehashing(hmap);

    HNode **found = h_lookup(&hmap->newer, key, eq);
    if (found)
    {
        return h_detach(&hmap->newer, found);
    }

    found = h_lookup(&hmap->older, key, eq);
    if (found)
    {
        return h_detach(&hmap->older, found);
    }

    return NULL;
}

void hm_clear(HMap *hmap)
{
    free(hmap->newer.tab);
    free(hmap->older.tab);
    *hmap = HMap{};
}

size_t hm_size(HMap *hmap)
{
    return hmap->newer.size + hmap->older.size;
}