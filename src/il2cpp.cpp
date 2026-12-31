#include "il2cpp.h"

#include <elf.h>
#include <cstdio>
#include <cstring>
#include "log.h"

namespace il2 {
namespace {

struct FindCtx {
  const char* suffix;
  Module* out;
  bool found;
};

bool EndsWith(const char* s, const char* suf) {
  size_t a = strlen(s), b = strlen(suf);
  return a >= b && memcmp(s + a - b, suf, b) == 0;
}

std::string ReadBuildId(const Module& m) {
  for (size_t i = 0; i < m.phnum; ++i) {
    if (m.phdr[i].p_type != PT_NOTE) continue;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(m.bias + m.phdr[i].p_vaddr);
    const uint8_t* end = p + m.phdr[i].p_memsz;
    while (p + sizeof(ElfW(Nhdr)) <= end) {
      const auto* nh = reinterpret_cast<const ElfW(Nhdr)*>(p);
      const uint8_t* name = p + sizeof(ElfW(Nhdr));
      size_t namesz = (nh->n_namesz + 3u) & ~3u;
      size_t descsz = (nh->n_descsz + 3u) & ~3u;
      const uint8_t* desc = name + namesz;
      if (desc + descsz > end) break;
      if (nh->n_type == NT_GNU_BUILD_ID && nh->n_namesz == 4 && memcmp(name, "GNU", 4) == 0) {
        std::string hex;
        char b[3];
        for (uint32_t k = 0; k < nh->n_descsz; ++k) {
          snprintf(b, sizeof b, "%02x", desc[k]);
          hex += b;
        }
        return hex;
      }
      p = desc + descsz;
    }
  }
  return {};
}

int Callback(dl_phdr_info* info, size_t, void* data) {
  auto* c = static_cast<FindCtx*>(data);
  if (!info->dlpi_name || !*info->dlpi_name || !EndsWith(info->dlpi_name, c->suffix)) return 0;
  c->out->bias = info->dlpi_addr;
  c->out->phdr = info->dlpi_phdr;
  c->out->phnum = info->dlpi_phnum;
  c->out->path = info->dlpi_name;
  c->out->buildId = ReadBuildId(*c->out);
  c->found = true;
  return 1;
}

uint32_t GnuHash(const char* s) {
  uint32_t h = 5381;
  for (; *s; ++s) h = (h << 5) + h + static_cast<uint8_t>(*s);
  return h;
}
uint32_t SysvHash(const char* s) {
  uint32_t h = 0;
  while (*s) {
    h = (h << 4) + static_cast<uint8_t>(*s++);
    uint32_t g = h & 0xf0000000u;
    if (g) h ^= g >> 24;
    h &= ~g;
  }
  return h;
}

}  // namespace

bool FindLoadedModule(const char* nameSuffix, Module& out) {
  FindCtx c{nameSuffix, &out, false};
  dl_iterate_phdr(Callback, &c);
  return c.found;
}

void* FindExport(const Module& m, const char* symbol) {
  const ElfW(Dyn)* dyn = nullptr;
  for (size_t i = 0; i < m.phnum; ++i)
    if (m.phdr[i].p_type == PT_DYNAMIC) dyn = reinterpret_cast<const ElfW(Dyn)*>(m.bias + m.phdr[i].p_vaddr);
  if (!dyn) return nullptr;

  auto fix = [&](uintptr_t v) { return v < m.bias ? v + m.bias : v; };  // vaddr atau sudah absolut
  const char* strtab = nullptr;
  const ElfW(Sym)* symtab = nullptr;
  const uint32_t* gnu = nullptr;
  const uint32_t* sysv = nullptr;
  for (const ElfW(Dyn)* d = dyn; d->d_tag != DT_NULL; ++d) {
    switch (d->d_tag) {
      case DT_STRTAB:   strtab = reinterpret_cast<const char*>(fix(d->d_un.d_ptr)); break;
      case DT_SYMTAB:   symtab = reinterpret_cast<const ElfW(Sym)*>(fix(d->d_un.d_ptr)); break;
      case DT_GNU_HASH: gnu = reinterpret_cast<const uint32_t*>(fix(d->d_un.d_ptr)); break;
      case DT_HASH:     sysv = reinterpret_cast<const uint32_t*>(fix(d->d_un.d_ptr)); break;
      default: break;
    }
  }
  if (!strtab || !symtab) return nullptr;

  if (gnu) {
    const uint32_t nbuckets = gnu[0], symoffset = gnu[1], bloomSize = gnu[2];
    const auto* bloom = reinterpret_cast<const uint64_t*>(gnu + 4);
    const uint32_t* buckets = reinterpret_cast<const uint32_t*>(bloom + bloomSize);
    const uint32_t* chain = buckets + nbuckets;
    if (nbuckets == 0) return nullptr;
    const uint32_t h = GnuHash(symbol);
    uint32_t idx = buckets[h % nbuckets];
    if (idx < symoffset) return nullptr;
    for (;; ++idx) {
      const uint32_t ch = chain[idx - symoffset];
      if (((ch ^ h) >> 1) == 0) {
        const ElfW(Sym)& s = symtab[idx];
        if (s.st_shndx != SHN_UNDEF && strcmp(strtab + s.st_name, symbol) == 0)
          return reinterpret_cast<void*>(m.bias + s.st_value);
      }
      if (ch & 1) break;
    }
    return nullptr;
  }
  if (sysv) {
    const uint32_t nbucket = sysv[0];
    const uint32_t* bucket = sysv + 2;
    const uint32_t* chain = bucket + nbucket;
    if (nbucket == 0) return nullptr;
    for (uint32_t i = bucket[SysvHash(symbol) % nbucket]; i; i = chain[i]) {
      const ElfW(Sym)& s = symtab[i];
      if (s.st_shndx != SHN_UNDEF && strcmp(strtab + s.st_name, symbol) == 0)
        return reinterpret_cast<void*>(m.bias + s.st_value);
    }
  }
  return nullptr;
}

bool LoadApi(const Module& m, Api& a, std::string& err) {
  struct Entry { const char* name; void** dst; };
  const Entry table[] = {
      {"il2cpp_domain_get", reinterpret_cast<void**>(&a.domain_get)},
      {"il2cpp_thread_attach", reinterpret_cast<void**>(&a.thread_attach)},
      {"il2cpp_domain_get_assemblies", reinterpret_cast<void**>(&a.domain_get_assemblies)},
      {"il2cpp_assembly_get_image", reinterpret_cast<void**>(&a.assembly_get_image)},
      {"il2cpp_image_get_name", reinterpret_cast<void**>(&a.image_get_name)},
      {"il2cpp_class_from_name", reinterpret_cast<void**>(&a.class_from_name)},
      {"il2cpp_class_get_field_from_name", reinterpret_cast<void**>(&a.class_get_field_from_name)},
      {"il2cpp_field_get_offset", reinterpret_cast<void**>(&a.field_get_offset)},
      {"il2cpp_class_get_method_from_name", reinterpret_cast<void**>(&a.class_get_method_from_name)},
  };
  for (const auto& e : table) {
    *e.dst = FindExport(m, e.name);
    if (!*e.dst) {
      err = std::string("ekspor tidak ditemukan: ") + e.name + " (il2cpp di-strip/di-rename?)";
      return false;
    }
  }
  return true;
}

const void* FindImage(const Api& a, const char* imageName) {
  void* dom = a.domain_get();
  if (!dom) return nullptr;
  size_t n = 0;
  void** as = a.domain_get_assemblies(dom, &n);
  if (!as || n == 0 || n > 4096) return nullptr;
  for (size_t i = 0; i < n; ++i) {
    const void* img = as[i] ? a.assembly_get_image(as[i]) : nullptr;
    const char* nm = img ? a.image_get_name(img) : nullptr;
    if (nm && strcmp(nm, imageName) == 0) return img;
  }
  return nullptr;
}

static void* FindClass(const Api& a, const char* image, const char* ns, const char* klass, std::string& err) {
  const void* img = FindImage(a, image);
  if (!img) { err = std::string("image tidak ditemukan: ") + image; return nullptr; }
  void* k = a.class_from_name(img, ns, klass);
  if (!k) err = std::string("class tidak ditemukan: ") + ns + "." + klass + " di " + image;
  return k;
}

bool ResolveMethod(const Api& a, const Module& m, const cfg::MethodRef& r, void** fn, std::string& err) {
  void* k = FindClass(a, r.image, r.ns, r.klass, err);
  if (!k) return false;
  const void* mi = a.class_get_method_from_name(k, r.name, r.argc);
  if (!mi) { err = std::string("method tidak ditemukan: ") + r.klass + "::" + r.name; return false; }
  void* p = *reinterpret_cast<void* const*>(mi);  // MethodInfo::methodPointer adalah anggota pertama
  if (!p) { err = std::string("methodPointer null: ") + r.klass + "::" + r.name; return false; }
  const uintptr_t v = reinterpret_cast<uintptr_t>(p);
  if (v < m.bias) { err = "methodPointer di luar libil2cpp"; return false; }
  const uint64_t rva = v - m.bias;
  if (r.dumpRva != 0 && rva != r.dumpRva) {
    char b[160];
    snprintf(b, sizeof b, "%s::%s RVA runtime 0x%llx != dump 0x%llx (beda build?)", r.klass, r.name,
             (unsigned long long)rva, (unsigned long long)r.dumpRva);
    err = b;
    return false;
  }
  *fn = p;
  return true;
}

bool ResolveFieldOffset(const Api& a, const cfg::FieldRef& r, uint32_t* off, std::string& err) {
  void* k = FindClass(a, r.image, r.ns, r.klass, err);
  if (!k) return false;
  void* f = a.class_get_field_from_name(k, r.name);
  if (!f) { err = std::string("field tidak ditemukan: ") + r.klass + "." + r.name; return false; }
  const size_t o = a.field_get_offset(f);
  if (o != r.dumpOffset) {
    char b[160];
    snprintf(b, sizeof b, "%s.%s offset runtime 0x%zx != dump 0x%x", r.klass, r.name, o, r.dumpOffset);
    err = b;
    return false;
  }
  *off = static_cast<uint32_t>(o);
  return true;
}

}  // namespace il2
