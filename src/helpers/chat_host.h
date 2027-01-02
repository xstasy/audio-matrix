#pragma once
#include <memory>
namespace chat {
class Host {
  public:
    Host();
    ~Host();
    void refresh();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace chat
