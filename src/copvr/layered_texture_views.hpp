#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace copvr::layerview {
using TextureViewFn=void(*)(GLuint,GLenum,GLuint,GLenum,GLuint,GLuint,GLuint,GLuint);
struct ReadState {GLuint view{};};
struct Owner {std::shared_ptr<ReadState> state;GLuint storage{};unsigned layer{};};
inline std::unordered_map<GLuint,Owner> owners;
inline std::uint64_t epoch{};
inline std::uint64_t structuralEpoch{};
class Alias {
    std::weak_ptr<ReadState> state_;
    bool layered_{};
public:
    bool layered()const{return layered_;}
    void assign(GLuint view){auto found=owners.find(view);const bool layered=found!=owners.end();std::weak_ptr<ReadState> next=layered?found->second.state:std::weak_ptr<ReadState>();
        if(layered_!=layered||state_.owner_before(next)||next.owner_before(state_)){++epoch;++structuralEpoch;}
        layered_=layered;state_=std::move(next);}
    GLuint resolve(GLuint raw)const{if(!layered_)return raw;auto state=state_.lock();return state?state->view:0;}
};
class Storage {
    GLuint storage_{};
    std::vector<GLuint> views_;
    unsigned read_{},write_{};
    std::shared_ptr<ReadState> state_;
public:
    Storage()=default;
    Storage(const Storage&)=delete;
    Storage& operator=(const Storage&)=delete;
    ~Storage(){reset();}
    bool create(unsigned width,unsigned height,GLenum format,unsigned layers,TextureViewFn makeView){
        if(storage_||!makeView||!width||!height||layers<2)return false;
        GLint maximum{};glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS,&maximum);
        if(layers>unsigned(maximum))return false;
        GLint previousArray{},previous2D{};
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&previousArray);glGetIntegerv(GL_TEXTURE_BINDING_2D,&previous2D);
        glGenTextures(1,&storage_);glBindTexture(GL_TEXTURE_2D_ARRAY,storage_);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,format,width,height,layers);
        views_.resize(layers);glGenTextures(layers,views_.data());
        for(unsigned i=0;i<layers;++i)makeView(views_[i],GL_TEXTURE_2D,storage_,format,0,1,i,1);
        const auto error=glGetError();
        glBindTexture(GL_TEXTURE_2D_ARRAY,previousArray);glBindTexture(GL_TEXTURE_2D,previous2D);
        if(error!=GL_NO_ERROR){reset();return false;}
        if(!state_)state_=std::make_shared<ReadState>();state_->view=readView();
        for(unsigned i=0;i<views_.size();++i)owners.emplace(views_[i],Owner{state_,storage_,i});
        ++epoch;++structuralEpoch;return true;
    }
    void reset(){
        if(!storage_&&views_.empty())return;
        if(state_)state_->view=0;
        for(auto view:views_)owners.erase(view);
        if(!views_.empty())glDeleteTextures(GLsizei(views_.size()),views_.data());
        if(storage_)glDeleteTextures(1,&storage_);
        storage_=0;views_.clear();read_=write_=0;++epoch;++structuralEpoch;
    }
    bool read(unsigned layer){if(layer>=views_.size())return false;if(read_!=layer){read_=layer;state_->view=readView();++epoch;}return true;}
    bool write(unsigned layer){if(layer>=views_.size())return false;write_=layer;return true;}
    GLuint readView()const{return views_.empty()?0:views_[read_];}
    GLuint writeView()const{return views_.empty()?0:views_[write_];}
    GLuint view(unsigned layer)const{return layer<views_.size()?views_[layer]:0;}
    GLuint storage()const{return storage_;}
    unsigned layers()const{return unsigned(views_.size());}
};
inline GLuint resolveRead(GLuint view){if(owners.empty())return view;auto found=owners.find(view);return found==owners.end()?view:found->second.state->view;}
struct CopySource {GLuint name{};GLenum target{GL_TEXTURE_2D};unsigned layer{};};
inline CopySource copySource(GLuint view){auto found=owners.find(view);return found==owners.end()?CopySource{view,GL_TEXTURE_2D,0}:
    CopySource{found->second.storage,GL_TEXTURE_2D_ARRAY,found->second.layer};}
}
