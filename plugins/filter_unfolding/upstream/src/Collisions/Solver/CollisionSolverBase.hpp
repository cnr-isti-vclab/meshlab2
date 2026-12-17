
#pragma once

// C++ Headers
#include <ctime>
#include <functional>

// Project Headers
#include <Collisions/Detector/CollisionDetector.hpp>
#include <Datastructures/Polygon/PolygonList.hpp>
#include <Datastructures/Unfolding/UnfoldTreeList.hpp>

class CollisionSolverBase{
public:
  CollisionSolverBase(UnfoldTreeList* unfoldTreeList, PolygonList* polygonList, CollisionDetector* collisionDetector);

  void interruptSolve();

  void setUnfoldTreeList(UnfoldTreeList* unfoldTreeList);
  // MeshLab: called once per iteration of solve(), which stops when it returns true. The
  // host uses it for a wall-clock budget, progress and cancellation: interruptSolve() needs
  // a second thread, and the budget in seconds is CPU time checked against whole seconds.
  void setStopCheck(std::function<bool(unsigned long iterations, size_t collisions)> stopCheck);
  virtual int solve(const unsigned long seconds = 0) = 0;

protected:
  CollisionDetector*  m_collisionDetector;
  bool                m_interruptSolving;
  PolygonList*        m_polygonList;
  std::clock_t        m_startTime;
  UnfoldTreeList*     m_unfoldTreeList;
  std::function<bool(unsigned long, size_t)> m_stopCheck; // MeshLab: see setStopCheck()

  bool evaluate();

  unsigned long getRuntime() const;
};
