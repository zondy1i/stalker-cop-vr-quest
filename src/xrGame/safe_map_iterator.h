////////////////////////////////////////////////////////////////////////////
//	Module 		: safe_map_iterator.h
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : Safe map iterator template
////////////////////////////////////////////////////////////////////////////

#pragma once

template <typename _key_type, typename _data_type, typename _predicate = std::less<_key_type>,
    bool use_time_limit = true, typename _cycle_type = u64, bool use_first_update = true>
class CSafeMapIterator
{
public:
    typedef xr_map<_key_type, _data_type*, _predicate> _REGISTRY;
    typedef typename _REGISTRY::iterator _iterator;
    typedef typename _REGISTRY::const_iterator _const_iterator;

protected:
    _REGISTRY m_objects;
    _cycle_type m_cycle_count;
    _iterator m_next_iterator;
    CTimer m_timer;
    float m_max_process_time;
    bool m_first_update;
    // A sliced pass owns keys only. Callbacks may erase/reinsert any object.
    xr_vector<_key_type> m_slice_keys;
    size_t m_slice_cursor = 0;
    bool m_slice_active = false;
    bool m_slice_open = false;
    size_t m_slice_initial_size = 0;

protected:
    IC void update_next();
    IC _iterator& next();
    IC void start_timer();
    IC bool time_over();

public:
    IC CSafeMapIterator();
    virtual ~CSafeMapIterator();
    IC void add(const _key_type& id, _data_type* value, bool no_assert = false);
    IC void remove(const _key_type& id, bool no_assert = false);
    template <typename _update_predicate>
    IC u32 update(const _update_predicate& predicate, bool const iterate_as_first_time_next_time);
    IC void set_process_time(const float& process_time);
    IC const _REGISTRY& objects() const;
    IC void clear();
    IC bool empty() const;
    IC void begin();
    struct SliceResult
    {
        u32 callbacks = 0, missing = 0, already_visited = 0, retry_next_cycle = 0;
        bool complete = true;
    };
    IC void begin_slice_cycle();
    IC void cancel_slice_cycle();
    IC bool slice_pending() const { return m_slice_active; }
    IC bool slice_cycle_open() const { return m_slice_open; }
    IC void seal_slice_cycle() { m_slice_open = false; }
    IC size_t slice_remaining() const { return m_slice_active ? m_slice_keys.size() - m_slice_cursor : 0; }
    IC size_t slice_size() const { return m_slice_keys.size(); }
    IC size_t slice_admissions() const { return m_slice_keys.size() - m_slice_initial_size; }
    template <typename _update_predicate>
    IC SliceResult update_slice(const _update_predicate& predicate, float budget_seconds, bool force_complete);
};

#include "safe_map_iterator_inline.h"
