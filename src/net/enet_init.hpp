#pragma once
// Reference-counted enet_initialize / enet_deinitialize shared by Session and
// the LAN discovery sockets.
namespace md::net {
bool enet_acquire();
void enet_release();
}  // namespace md::net
