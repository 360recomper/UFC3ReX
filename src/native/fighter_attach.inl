// Called only under g_mirror_mutex. Do not hold the view registry lock while
// entering the video device. The draw path already owns the device lock.
void KitRelease(GuestTexture* src){
  std::lock_guard guard(kit::links);
  auto it=kit::bindings.find(src);
  if(it==kit::bindings.end())return;
  auto slot=Video::RetireSlot("kit");
  for(auto* view:{it->second.map,it->second.detail})
    if(view)g_pending_native_destroy[slot].emplace_back(view);
  if(it->second.hair)kit::pendingHair[slot].push_back(std::move(it->second.hair));
  kit::bindings.erase(it);
}
GuestTexture* KitImage(const kit::Load& p,kit::Asset asset){
  using namespace kit;
  auto& buf=p.data[asset];
  const bool bc=asset==Body||asset==Bump,eye=asset==Eyes;
  const u32 w=bc?4096:eye?1024:3648,h=bc?4096:eye?1024:6912,rows=bc?4096:eye?1024:2208;
  std::vector<BCMipLevel> levels;
  std::vector<Data> padded(6);
  size_t pos=0;
  for(unsigned j=0;j<(asset==Body?5u:6u);j++){
    u32 width=w>>j,height=rows>>j,row=width*4,pitch=(row+255)&~255u,lines=bc?height/4:height;
    auto* data=buf.data()+pos;
    if(pos+size_t(row)*lines>buf.size())return nullptr;
    if(row!=pitch){
      auto& dest=padded[j];dest.resize(size_t(pitch)*lines);
      for(unsigned y=0;y<lines;y++)std::memcpy(dest.data()+pitch*y,data+row*y,row);
      data=dest.data();
    }
    levels.push_back({data,size_t(pitch)*lines,width,height,pitch/4});
    pos+=size_t(row)*lines;
  }
  if(pos!=buf.size())return nullptr;
  // The face is a top band. Only a verified head strip can sample it.
  return BuildBCMirrorTexture2DMips(w,h,u32(bc?xe::TextureFormat::k_DXT4_5:xe::TextureFormat::k_8_8_8_8),levels.data(),u32(levels.size()));
}
void KitAttach(GuestTexture* src,const kit::Match& m){
  using namespace kit;
  if(!m.owner || m.owner!=lanes[m.owner->lane].load())return;
  const auto& p=*m.owner;
  Binding link{};link.owner=m.owner;link.kind=m.kind;
  SetMirrorReuseTarget(nullptr);
  auto image=[&](Asset asset){
    GuestTexture* found=nullptr;
    {
      std::lock_guard guard(links);
      for(auto& [address,b]:bindings){
        if(b.kind!=m.kind)continue;
        auto old=b.owner.lock();
        if(!old || old->data[asset]!=p.data[asset])continue;
        found=asset==Body||asset==Bump?b.map:b.detail;
        if(found)break;
      }
    }
    // Same asset role determines the entire destination and mip layout.
    if(found && REXCVAR_GET(ufc3_share_bc)){
      if(auto* t=NewSnapshotView(found)){
        BD_INFO("[kit] shared serial={} asset={} bytes={} slots={}/{}",p.serial,unsigned(asset),p.data[asset].size(),found->descriptorIndex,t->descriptorIndex);
        return t;
      }
    }
    return KitImage(p,asset);
  };
  if(m.kind==Atlas)link.hair=std::make_shared<Strands>();
  else if(m.kind==EyeRef)link.detail=image(Eyes);
  else{
    link.map=image(m.kind==ColorRef?Body:Bump);
    link.detail=image(m.kind==ColorRef?Face:Relief);
  }
  if(!link.hair && (!link.detail || (!link.map && m.kind!=EyeRef))){
    for(auto* t:{link.map,link.detail})if(t)g_pending_native_destroy[Video::RetireSlot("kit")].emplace_back(t);
    BD_WARN("[kit] upload fallback serial={} kind={}",p.serial,unsigned(m.kind));return;
  }
  if(REXCVAR_GET(ufc3_kit_trace))
    BD_INFO("[kit] linked serial={} lane={} kind={} source={} map={} detail={}",p.serial,p.lane,unsigned(m.kind),src->descriptorIndex,link.map?int(link.map->descriptorIndex):-1,link.detail?int(link.detail->descriptorIndex):-1);
  std::lock_guard guard(links);
  bindings.emplace(src,std::move(link));
}
