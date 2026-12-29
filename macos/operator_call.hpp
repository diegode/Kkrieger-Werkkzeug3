#pragma once

#include <tuple>
#include <type_traits>

class KObject;
using KOpArg = std::uintptr_t;

// The export stores 32-bit words. Pointers that the player adds at runtime
// occupy a full machine word and must never be written into serialized data.
template<class T>
T ReadOperatorArg(const KOpArg *&args)
{
  if constexpr(std::is_same_v<T,const KOpArg *>)
    return args;
  else if constexpr(std::is_pointer_v<T>)
    return reinterpret_cast<T>(*args++);
  else if constexpr(std::is_integral_v<T>)
    return static_cast<T>(*args++);
  else
  {
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T)%sizeof(sU32)==0);
    sU32 words[sizeof(T)/sizeof(sU32)];
    for(sU32 &word : words)
      word = static_cast<sU32>(*args++);
    T value;
    std::memcpy(&value,words,sizeof(value));
    return value;
  }
}

class KOperatorHandler
{
  using Function = void (*)();
  using Invoke = KObject *(*)(Function,const KOpArg *);

  Function Code = nullptr;
  Invoke Call = nullptr;
  unsigned RequiredWords = 0;

  template<class T>
  static constexpr unsigned Words()
  {
    if constexpr(std::is_same_v<T,const KOpArg *>) return 0;
    if constexpr(std::is_pointer_v<T> || std::is_integral_v<T>) return 1;
    return sizeof(T)/sizeof(sU32);
  }

  template<class R,class... T>
  static KObject *Dispatch(Function code,const KOpArg *args)
  {
    auto function = reinterpret_cast<R (*)(T...)>(code);
    std::tuple<T...> values{ReadOperatorArg<T>(args)...};
    if constexpr(std::is_void_v<R>)
    {
      std::apply(function,values);
      return nullptr;
    }
    else
      return std::apply(function,values);
  }

public:
  KOperatorHandler(std::nullptr_t = nullptr) {}

  template<class R,class... T>
  KOperatorHandler(R (*function)(T...))
    : Code(reinterpret_cast<Function>(function)), Call(Dispatch<R,T...>), RequiredWords((0+...+Words<T>())) {}

  KObject *operator()(const KOpArg *args,unsigned words,int operation) const
  {
    if(words<RequiredWords)
      sFatal("Operator %d supplied %d words to a handler requiring %d",operation,words,RequiredWords);
    return Call(Code,args);
  }

  template<class F>
  bool operator==(F function) const { return Code==reinterpret_cast<Function>(function); }
};

#define K_VARIABLE_INPUT(type,name) const KOpArg *name
#define K_INPUT_AT(type,name,index) reinterpret_cast<type *>(name[index])
