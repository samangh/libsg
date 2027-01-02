#pragma once

#include <sg/buffer.h>
#include <sg/math.h>

#include <string>
#include <vector>

namespace sg::data {

class IChannelBase {
  public:
    IChannelBase() = default;
    virtual ~IChannelBase() = default;

    [[nodiscard]] virtual std::string name() const noexcept = 0;
    virtual void name(std::string) noexcept = 0;

    [[nodiscard]] virtual std::vector<std::string> hierarchy() const noexcept = 0;
    virtual void hierarchy(std::vector<std::string>) noexcept = 0;

    [[nodiscard]] virtual size_t size_bytes() const noexcept = 0;
    [[nodiscard]] virtual size_t count() const noexcept = 0;
    [[nodiscard]] virtual bool empty() const noexcept = 0;

    /* No comparison operators on purpose: a channel is both a label and a container, so `==` would
     * have to mean either "the same channel" or "the same data", and silently picking one is a
     * trap. A virtual `==` taking the base is worse still -- it compares a vector_channel<int>
     * equal to a vector_channel<double>, and an override in a derived class breaks symmetry,
     * because the dispatch only sees the left operand.
     *
     * If you need either, add it where it can be said plainly: a named free function
     * (same_channel(a, b), or a comparator struct for an ordered container) for identity, and a
     * non-member operator== on IContiguousChannel<T> for the data, which cannot then be asked to
     * compare channels of different types. */
};

class IContiguousChannelBase: public IChannelBase {
  public:
    virtual void from_bytes(const void*, size_t byteCount)=0;

    /* Return the stored pointer.*/
    [[nodiscard]] virtual const void *get() const noexcept = 0;
    [[nodiscard]] virtual void *get() noexcept = 0;
};

template <typename T> class IContiguousChannel : public virtual IContiguousChannelBase {
  public:
    typedef T                                value_type;
    typedef std::size_t                      size_type;
    typedef sg::contiguous_iterator<T>       iterator_type;
    typedef sg::contiguous_iterator<const T> const_iterator_type;
    typedef T&                               reference;
    typedef const T&                         const_reference;

    IContiguousChannel() =default;

    /* Return the stored pointer.*/
    [[nodiscard]] const void* get() const noexcept override {return data();}
    [[nodiscard]] void* get() noexcept override {return data();}

    [[nodiscard]] virtual const T *data() const noexcept = 0;
    [[nodiscard]] virtual T *data() noexcept = 0;

    [[nodiscard]] size_t size_bytes() const noexcept override { return count() * sizeof(T); }
    [[nodiscard]] virtual bool empty() const noexcept override { return count() == 0; }

    /* iterators */
    [[nodiscard]] iterator_type begin() { return iterator_type(data()); }
    [[nodiscard]] iterator_type end() { return begin() + count(); }

    /* const interators */
    [[nodiscard]] const_iterator_type begin() const { return const_iterator_type(data()); }
    [[nodiscard]] const_iterator_type end() const { return begin() + count(); }
    [[nodiscard]] const_iterator_type cbegin() const { return begin(); }
    [[nodiscard]] const_iterator_type cend() const { return end(); }

    /* front/back */
    [[nodiscard]] reference front() { return *begin(); }
    [[nodiscard]] reference back() { return *(end() - 1); }

    /* const front/back */
    [[nodiscard]] const_reference front() const {return *begin();}
    [[nodiscard]] const_reference back() const {return *(end() - 1);}

    [[nodiscard]] reference       operator[](size_t i) { return data()[i]; };
    [[nodiscard]] const_reference operator[](size_t i) const { return data()[i]; };

    [[nodiscard]] reference at(size_t i){ return (*this)[i];}
    [[nodiscard]] const_reference at(size_t i) const{ return (*this)[i];}
};

using IContigiousChannelBase [[deprecated("misspelled, use IContiguousChannelBase")]] =
    IContiguousChannelBase;
template <typename T>
using IContigiousChannel [[deprecated("misspelled, use IContiguousChannel")]] =
    IContiguousChannel<T>;

typedef sg::data::IContiguousChannel<double> t_chan_double;

} // namespace sg::data
