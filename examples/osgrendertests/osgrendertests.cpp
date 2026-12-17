// Renders random scenes with culling off, with every frustum plane tested, and normally. All three have to give the same pixels.

#include "SoftwareContext.h"

#include <osg/ArgumentParser>
#include <osg/Camera>
#include <osg/ClipNode>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osg/TexEnv>
#include <osg/Texture2D>
#include <osgDB/WriteFile>
#include <osgUtil/CullVisitor>
#include <osgViewer/Viewer>

#include <algorithm>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace
{
    constexpr int SIZE = 256;

    enum class Culling
    {
        Off,
        AllPlanes,
        Normal,
    };

    struct PushAllPlanes : osg::NodeCallback
    {
        void operator()(osg::Node* node, osg::NodeVisitor* nv) override
        {
            auto* cv = static_cast<osgUtil::CullVisitor*>(nv);
            cv->pushCullingSet();
            traverse(node, nv);
            cv->popCullingSet();
        }
    };

    // Same as PlaneCullCallback in OpenMW's water.cpp
    struct CullBelowWater : osg::NodeCallback
    {
        void operator()(osg::Node* node, osg::NodeVisitor* nv) override
        {
            auto* cv = static_cast<osgUtil::CullVisitor*>(nv);
            osg::Polytope& frustum = cv->getProjectionCullingStack().back().getFrustum();
            const osg::Polytope::PlaneList original = frustum.getPlaneList();
            osg::Plane plane(0, 0, 1, 0);
            plane.transform(*cv->getModelViewMatrix());
            frustum.add(plane);
            traverse(node, nv);
            cv->getProjectionCullingStack().back().getFrustum().set(original);
        }
    };

    struct CountDrawn : osg::Drawable::DrawCallback
    {
        explicit CountDrawn(unsigned& count)
            : _count(count)
        {
        }

        void drawImplementation(osg::RenderInfo& renderInfo, const osg::Drawable* drawable) const override
        {
            ++_count;
            drawable->drawImplementation(renderInfo);
        }

        unsigned& _count;
    };

    struct ReadPixels : osg::Camera::DrawCallback
    {
        void operator()(osg::RenderInfo&) const override
        {
            _image->readPixels(0, 0, SIZE, SIZE, GL_RGBA, GL_UNSIGNED_BYTE);
            _error = glGetError();
        }

        osg::ref_ptr<osg::Image> _image = new osg::Image;
        mutable GLenum _error = GL_NO_ERROR;
    };

    class SceneBuilder
    {
    public:
        SceneBuilder(unsigned seed, Culling culling, unsigned& numDrawn)
            : _random(seed)
            , _culling(culling)
            , _countDrawn(new CountDrawn(numDrawn))
        {
        }

        osg::ref_ptr<osg::Group> build()
        {
            osg::ref_ptr<osg::Group> objects = new osg::Group;
            for (int i = 0; i < 3; ++i)
                objects->addChild(createSubgraph(5, 18.f));

            osg::ref_ptr<osg::Texture2D> reflection = new osg::Texture2D;
            reflection->setTextureSize(SIZE, SIZE);
            reflection->setInternalFormat(GL_RGBA);
            reflection->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
            reflection->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(objects);
            root->addChild(createReflection(*objects, *reflection));
            root->addChild(createOverlay(*reflection));
            root->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
            return root;
        }

    private:
        float random(float min, float max) { return min + (max - min) * float(_random() % 65536) / 65535.f; }

        osg::Vec3 randomVec(float extent)
        {
            const float x = random(-extent, extent);
            const float y = random(-extent, extent);
            return osg::Vec3(x, y, random(-extent, extent));
        }

        osg::ref_ptr<osg::Geometry> createBox()
        {
            static const GLubyte indices[]
                = { 0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7, 0, 4, 1, 1, 4, 5, 2, 3, 6, 3, 7, 6, 0, 2, 4, 2, 6, 4, 1, 5, 3, 3, 5, 7 };
            const float size = random(0.2f, 1.5f);
            osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
            osg::ref_ptr<osg::Vec4Array> colors = new osg::Vec4Array;
            for (int i = 0; i < 8; ++i)
            {
                vertices->push_back(osg::Vec3(i & 1 ? size : -size, i & 2 ? size : -size, i & 4 ? size : -size));
                colors->push_back(osg::Vec4(random(0.2f, 1.f), random(0.2f, 1.f), random(0.2f, 1.f), 1.f));
            }
            osg::ref_ptr<osg::Geometry> box = new osg::Geometry;
            box->setVertexArray(vertices);
            box->setColorArray(colors, osg::Array::BIND_PER_VERTEX);
            box->addPrimitiveSet(new osg::DrawElementsUByte(GL_TRIANGLES, 36, indices));
            box->setUseDisplayList(false);
            box->setDrawCallback(_countDrawn);
            return box;
        }

        osg::ref_ptr<osg::Group> createSubgraph(int depth, float extent)
        {
            osg::ref_ptr<osg::Group> group;
            const osg::Vec3 axis = randomVec(1.f) + osg::Vec3(0, 0, 2);
            const osg::Matrix matrix
                = osg::Matrix::rotate(random(0.f, 6.28f), axis) * osg::Matrix::translate(randomVec(extent));
            if (random(0.f, 1.f) < 0.75f)
            {
                group = new osg::MatrixTransform(matrix);
                if (_culling == Culling::AllPlanes)
                    group->addCullCallback(new PushAllPlanes);
            }
            else
                group = new osg::Group;
            if (random(0.f, 1.f) < 0.03f)
                group->setCullingActive(false);
            group->addChild(createBox());
            for (int i = 0; depth > 0 && i < 3; ++i)
                group->addChild(createSubgraph(depth - 1, extent * 0.6f));
            return group;
        }

        osg::ref_ptr<osg::Camera> createReflection(osg::Group& objects, osg::Texture2D& texture)
        {
            osg::ref_ptr<osg::Camera> camera = new osg::Camera;
            camera->setRenderOrder(osg::Camera::PRE_RENDER);
            camera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
            camera->setReferenceFrame(osg::Camera::RELATIVE_RF);
            camera->setViewMatrix(osg::Matrix::scale(1, 1, -1));
            camera->setViewport(0, 0, SIZE, SIZE);
            camera->setClearColor(osg::Vec4(0, 0, 0.3f, 1));
            camera->attach(osg::Camera::COLOR_BUFFER, &texture);
            camera->setComputeNearFarMode(osg::CullSettings::DO_NOT_COMPUTE_NEAR_FAR);
            camera->setCullingMode(
                _culling == Culling::Off ? osg::CullSettings::NO_CULLING : osg::CullSettings::VIEW_FRUSTUM_CULLING);

            osg::ref_ptr<osg::ClipNode> clipNode = new osg::ClipNode;
            clipNode->addClipPlane(new osg::ClipPlane(0, osg::Plane(0, 0, 1, 0)));
            clipNode->setCullingActive(false);
            if (_culling != Culling::Off)
                clipNode->addCullCallback(new CullBelowWater);
            clipNode->addChild(&objects);
            camera->addChild(clipNode);
            return camera;
        }

        osg::ref_ptr<osg::Camera> createOverlay(osg::Texture2D& texture)
        {
            osg::ref_ptr<osg::Camera> camera = new osg::Camera;
            camera->setRenderOrder(osg::Camera::POST_RENDER);
            camera->setReferenceFrame(osg::Camera::ABSOLUTE_RF);
            camera->setProjectionMatrixAsOrtho2D(0, 1, 0, 1);
            camera->setViewMatrix(osg::Matrix::identity());
            camera->setClearMask(GL_DEPTH_BUFFER_BIT);
            osg::ref_ptr<osg::Geometry> quad
                = osg::createTexturedQuadGeometry(osg::Vec3(), osg::Vec3(0.5f, 0, 0), osg::Vec3(0, 0.5f, 0));
            quad->getOrCreateStateSet()->setTextureAttributeAndModes(0, &texture);
            quad->getOrCreateStateSet()->setTextureAttribute(0, new osg::TexEnv(osg::TexEnv::REPLACE));
            camera->addChild(quad);
            return camera;
        }

        std::mt19937 _random;
        Culling _culling;
        osg::ref_ptr<CountDrawn> _countDrawn;
    };

    struct Frame
    {
        osg::ref_ptr<osg::Image> _image;
        unsigned _numDrawn = 0;
        GLenum _error = GL_NO_ERROR;
    };

    Frame render(unsigned seed, Culling culling)
    {
        Frame frame;
        osgViewer::Viewer viewer;
        viewer.setThreadingModel(osgViewer::ViewerBase::SingleThreaded);
        viewer.setUpViewerAsEmbeddedInWindow(0, 0, SIZE, SIZE);
        viewer.setLightingMode(osg::View::NO_LIGHT);

        osg::Camera& camera = *viewer.getCamera();
        camera.setComputeNearFarMode(osg::CullSettings::DO_NOT_COMPUTE_NEAR_FAR);
        camera.setCullingMode(
            culling == Culling::Off ? osg::CullSettings::NO_CULLING : osg::CullSettings::VIEW_FRUSTUM_CULLING);
        camera.setProjectionMatrixAsPerspective(45, 1, 1, 60);
        camera.setViewMatrixAsLookAt(osg::Vec3(0, -22, 5), osg::Vec3(0, 0, 0), osg::Vec3(0, 0, 1));
        osg::ref_ptr<ReadPixels> readPixels = new ReadPixels;
        camera.setFinalDrawCallback(readPixels);

        viewer.setSceneData(SceneBuilder(seed, culling, frame._numDrawn).build());
        viewer.frame();
        frame._image = readPixels->_image;
        frame._error = readPixels->_error;
        return frame;
    }

    unsigned countDifferentPixels(const osg::Image& left, const osg::Image& right)
    {
        unsigned count = 0;
        for (int y = 0; y < SIZE; ++y)
            for (int x = 0; x < SIZE; ++x)
                count += std::memcmp(left.data(x, y), right.data(x, y), 4) != 0;
        return count;
    }

    unsigned countColors(const osg::Image& image)
    {
        std::vector<unsigned> pixels(SIZE * SIZE);
        std::memcpy(pixels.data(), image.data(), pixels.size() * 4);
        std::sort(pixels.begin(), pixels.end());
        return std::unique(pixels.begin(), pixels.end()) - pixels.begin();
    }
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments(&argc, argv);
    unsigned numSeeds = 100;
    std::string failedImages;
    while (arguments.read("--scenes", numSeeds)) {}
    while (arguments.read("--failed-images", failedImages)) {}

    const SoftwareContext context(SIZE, SIZE);
    std::cout << context.getRenderer() << ", " << osgGetVersion() << "\n";

    unsigned failures = 0;
    unsigned long drawn[3] = {};
    for (unsigned seed = 0; seed < numSeeds; ++seed)
    {
        const Frame frames[] = { render(seed, Culling::Off), render(seed, Culling::AllPlanes), render(seed, Culling::Normal) };
        for (int i = 0; i < 3; ++i)
            drawn[i] += frames[i]._numDrawn;

        const unsigned allPlanes = countDifferentPixels(*frames[0]._image, *frames[1]._image);
        const unsigned normal = countDifferentPixels(*frames[0]._image, *frames[2]._image);
        const bool error = std::any_of(std::begin(frames), std::end(frames), [](const Frame& f) { return f._error; });
        const bool blank = countColors(*frames[0]._image) < 100;
        const bool differentDrawables = frames[1]._numDrawn != frames[2]._numDrawn;
        if (allPlanes || normal || error || blank || differentDrawables)
        {
            ++failures;
            std::cout << "FAIL scene " << seed << ": " << normal << " pixels differ without culling, " << allPlanes
                      << " with all planes, drawn " << frames[2]._numDrawn << " instead of " << frames[1]._numDrawn
                      << (error ? ", OpenGL error" : "") << (blank ? ", blank" : "") << "\n";
            for (int i = 0; !failedImages.empty() && i < 3; ++i)
            {
                static const char* const names[] = { "-culling-off", "-all-planes", "-normal" };
                osgDB::writeImageFile(*frames[i]._image, failedImages + "/" + std::to_string(seed) + names[i] + ".png");
            }
        }
    }

    std::cout << "drawn: " << drawn[0] << " without culling, " << drawn[1] << " with all planes, " << drawn[2]
              << " normally\n"
              << numSeeds - failures << "/" << numSeeds << " scenes identical\n";
    return failures != 0 || drawn[2] >= drawn[0];
}
