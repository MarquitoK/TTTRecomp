local LIFE, LIFE_MAX, ACTION = 0x1A34, 0x1A38, 0x984

after(0x0890FBD0, function(c, f)
  local action = mem.u32(f + ACTION)
  if mem.u32(f) ~= 0 or action < 0xFA or action > 0xFE then return end
  log("life", mem.u32(f + LIFE), "->", mem.u32(f + LIFE_MAX))
  mem.u32(f + LIFE, mem.u32(f + LIFE_MAX))
end)
