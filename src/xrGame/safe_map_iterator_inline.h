////////////////////////////////////////////////////////////////////////////
//	Module 		: safe_map_iterator_inline.h
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : Safe map iterator template inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#define TEMPLATE_SPEZIALIZATION                                                                                        \
    template <typename _key_type, typename _data_type, typename _predicate, bool use_time_limit, typename _cycle_type, \
        bool use_first_update>

#define CSSafeMapIterator \
    CSafeMapIterator<_key_type, _data_type, _predicate, use_time_limit, _cycle_type, use_first_update>

TEMPLATE_SPEZIALIZATION
IC CSSafeMapIterator::CSafeMapIterator()
{
    m_cycle_count = 0;
    m_first_update = use_first_update;
    m_max_process_time = 0.f;
    update_next();
}

TEMPLATE_SPEZIALIZATION
CSSafeMapIterator::~CSafeMapIterator() {}
TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::add(const _key_type& id, _data_type* value, bool no_assert)
{
    _const_iterator I = m_objects.find(id);
    if (I != m_objects.end())
    {
        THROW2(no_assert, "Specified object has been already found in the registry!");
        return;
    }

    bool addition = m_objects.empty();

    m_objects.insert(std::make_pair(id, value));

    if (addition)
        m_next_iterator = m_objects.begin();
    // Keep an early-completed pass open until its scheduled due tick. A new
    // object must not wait an extra scheduler period just because it spawned
    // after the initial snapshot. Existing IDs are visited at most once/pass.
    if (m_slice_open && std::find(m_slice_keys.begin(), m_slice_keys.end(), id) == m_slice_keys.end())
    {
        m_slice_keys.push_back(id);
        m_slice_active = true;
    }
}

TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::remove(const _key_type& id, bool no_assert)
{
    _iterator I = m_objects.find(id);
    if (I == m_objects.end())
    {
        THROW2(no_assert, "Specified object hasn't been found in the registry!");
        return;
    }

    if (I == m_next_iterator)
        update_next();

    m_objects.erase(I);

    if (m_objects.empty())
        update_next();
}

TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::update_next()
{
    if (m_objects.empty())
        m_next_iterator = m_objects.begin();
    else
    {
        ++m_next_iterator;
        if (m_next_iterator == m_objects.end())
            m_next_iterator = m_objects.begin();
    }
}

TEMPLATE_SPEZIALIZATION
IC typename CSSafeMapIterator::_iterator& CSSafeMapIterator::next() { return (m_next_iterator); }
TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::start_timer() { m_timer.Start(); }
TEMPLATE_SPEZIALIZATION
IC bool CSSafeMapIterator::time_over()
{
    return (use_time_limit && !m_first_update && (m_timer.GetElapsed_sec() >= m_max_process_time));
}

TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::set_process_time(const float& process_time) { m_max_process_time = process_time; }
TEMPLATE_SPEZIALIZATION
IC const typename CSSafeMapIterator::_REGISTRY& CSSafeMapIterator::objects() const { return (m_objects); }
TEMPLATE_SPEZIALIZATION
template <typename _update_predicate>
IC u32 CSSafeMapIterator::update(const _update_predicate& predicate, bool const iterate_as_first_time_next_time)
{
    cancel_slice_cycle();
    if (empty())
        return (0);

    start_timer();
    ++m_cycle_count;
    _iterator I = next();
    VERIFY(I != m_objects.end());
    u32 i;
    for (i = 0; (I != m_objects.end()) && !time_over() && predicate(I, m_cycle_count, true); ++i)
    {
        update_next();
        predicate(I, m_cycle_count);
        I = next();
    }
    m_first_update = iterate_as_first_time_next_time;
    return (i);
}

TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::clear()
{
    cancel_slice_cycle();
    while (!objects().empty())
        remove(objects().begin()->first);
}

TEMPLATE_SPEZIALIZATION
IC bool CSSafeMapIterator::empty() const { return (objects().empty()); }
TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::begin()
{
    cancel_slice_cycle();
    m_next_iterator = m_objects.begin();
    m_first_update = true;
}

TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::cancel_slice_cycle()
{
    m_slice_active = false;
    m_slice_open = false;
    m_slice_initial_size = 0;
    m_slice_cursor = 0;
    m_slice_keys.clear(); // Keep capacity for the next pass.
}

TEMPLATE_SPEZIALIZATION
IC void CSSafeMapIterator::begin_slice_cycle()
{
    cancel_slice_cycle();
    m_slice_open = true;
    ++m_cycle_count;
    if (empty())
        return;
    m_slice_keys.reserve(m_objects.size());
    // Preserve the old round-robin starting point; no iterator survives a callback.
    const _iterator start = next();
    _iterator i = start;
    do
    {
        m_slice_keys.push_back(i->first);
        if (++i == m_objects.end())
            i = m_objects.begin();
    } while (i != start);
    m_slice_initial_size = m_slice_keys.size();
    m_slice_active = true;
}

TEMPLATE_SPEZIALIZATION
template <typename _update_predicate>
IC typename CSSafeMapIterator::SliceResult CSSafeMapIterator::update_slice(
    const _update_predicate& predicate, float budget_seconds, bool force_complete)
{
    SliceResult result;
    if (!m_slice_active)
        return result;
    start_timer();
    // Callbacks can spawn objects; a fixed watermark prevents an unbounded
    // recursive admission pass. The caller seals admissions before due work.
    const size_t watermark = m_slice_keys.size();
    while (m_slice_cursor < watermark && m_slice_cursor < m_slice_keys.size())
    {
        // One callback always makes progress; an indivisible callback can overrun.
        if (!force_complete && result.callbacks && m_timer.GetElapsed_sec() >= budget_seconds)
            break;
        const _key_type key = m_slice_keys[m_slice_cursor++];
        _iterator i = m_objects.find(key);
        if (i == m_objects.end())
        {
            ++result.missing;
            continue;
        }
        if (!predicate(i, m_cycle_count, true))
        {
            ++result.already_visited;
            continue;
        }
        m_next_iterator = i;
        update_next();
        predicate(i, m_cycle_count);
        ++result.callbacks;
        // Probe through a fresh lookup: switch_object may delete the old object
        // or reset its marker to request a retry in the NEXT bounded cycle.
        i = m_objects.find(key);
        if (i != m_objects.end() && predicate(i, m_cycle_count, false))
            ++result.retry_next_cycle;
    }
    result.complete = m_slice_cursor == m_slice_keys.size();
    m_slice_active = !result.complete;
    if (result.complete)
    {
        m_slice_active = false;
        m_first_update = false;
    }
    return result;
}

#undef TEMPLATE_SPEZIALIZATION
#undef CSSafeMapIterator
