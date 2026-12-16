// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_AIR_LLVM_H_
#define NIGHTCAP_SRC_AIR_LLVM_H_

// LLVM's C API, called through a private copy of the library. A driver that brings its own LLVM (llvmpipe, mesa's
// OpenGL) then never binds to ours, nor ours to it. Include this instead of any llvm-c header.

#include <llvm-c/BitReader.h>
#include <llvm-c/Core.h>
#include <llvm-c/Target.h>
#include <llvm/Config/llvm-config.h>

#include "nightcap/base/result.h"

#if LLVM_VERSION_MAJOR >= 22
#define NIGHTCAP_LLVM_SINCE_22(X) X(LLVMGetSwitchCaseValue)
#else
#define NIGHTCAP_LLVM_SINCE_22(X)
#endif

#define NIGHTCAP_LLVM_FUNCTIONS(X)           \
    X(LLVMABISizeOfType)                     \
    X(LLVMConstIntGetSExtValue)              \
    X(LLVMConstIntGetZExtValue)              \
    X(LLVMConstRealGetDouble)                \
    X(LLVMContextCreate)                     \
    X(LLVMContextDispose)                    \
    X(LLVMContextSetDiagnosticHandler)       \
    X(LLVMCountBasicBlocks)                  \
    X(LLVMCountIncoming)                     \
    X(LLVMCountParams)                       \
    X(LLVMCountStructElementTypes)           \
    X(LLVMCreateMemoryBufferWithMemoryRange) \
    X(LLVMDisposeMemoryBuffer)               \
    X(LLVMDisposeMessage)                    \
    X(LLVMDisposeModule)                     \
    X(LLVMGetAggregateElement)               \
    X(LLVMGetAllocatedType)                  \
    X(LLVMGetArrayLength2)                   \
    X(LLVMGetBasicBlockTerminator)           \
    X(LLVMGetCalledValue)                    \
    X(LLVMGetCondition)                      \
    X(LLVMGetConstOpcode)                    \
    X(LLVMGetDiagInfoDescription)            \
    X(LLVMGetElementType)                    \
    X(LLVMGetFCmpPredicate)                  \
    X(LLVMGetFirstBasicBlock)                \
    X(LLVMGetFirstFunction)                  \
    X(LLVMGetFirstInstruction)               \
    X(LLVMGetFirstUse)                       \
    X(LLVMGetGEPSourceElementType)           \
    X(LLVMGetICmpPredicate)                  \
    X(LLVMGetIncomingBlock)                  \
    X(LLVMGetIncomingValue)                  \
    X(LLVMGetIndices)                        \
    X(LLVMGetInitializer)                    \
    X(LLVMGetInstructionOpcode)              \
    X(LLVMGetInstructionParent)              \
    X(LLVMGetIntTypeWidth)                   \
    X(LLVMGetMaskValue)                      \
    X(LLVMGetMDNodeNumOperands)              \
    X(LLVMGetMDNodeOperands)                 \
    X(LLVMGetMDString)                       \
    X(LLVMGetModuleDataLayout)               \
    X(LLVMGetNamedMetadataNumOperands)       \
    X(LLVMGetNamedMetadataOperands)          \
    X(LLVMGetNextBasicBlock)                 \
    X(LLVMGetNextFunction)                   \
    X(LLVMGetNextInstruction)                \
    X(LLVMGetNextUse)                        \
    X(LLVMGetNumArgOperands)                 \
    X(LLVMGetNumIndices)                     \
    X(LLVMGetNumMaskElements)                \
    X(LLVMGetNumOperands)                    \
    X(LLVMGetNumSuccessors)                  \
    X(LLVMGetOperand)                        \
    X(LLVMGetParam)                          \
    X(LLVMGetPointerAddressSpace)            \
    X(LLVMGetReturnType)                     \
    X(LLVMGetSuccessor)                      \
    X(LLVMGetTypeKind)                       \
    X(LLVMGetUndefMaskElem)                  \
    X(LLVMGetUser)                           \
    X(LLVMGetValueName)                      \
    X(LLVMGetValueName2)                     \
    X(LLVMGetVectorSize)                     \
    X(LLVMGlobalGetValueType)                \
    X(LLVMIsAAllocaInst)                     \
    X(LLVMIsAArgument)                       \
    X(LLVMIsACastInst)                       \
    X(LLVMIsAConstant)                       \
    X(LLVMIsAConstantExpr)                   \
    X(LLVMIsAConstantFP)                     \
    X(LLVMIsAConstantInt)                    \
    X(LLVMIsAFunction)                       \
    X(LLVMIsAGetElementPtrInst)              \
    X(LLVMIsAGlobalVariable)                 \
    X(LLVMIsAInsertValueInst)                \
    X(LLVMIsAInstruction)                    \
    X(LLVMIsAPHINode)                        \
    X(LLVMIsAReturnInst)                     \
    X(LLVMIsASelectInst)                     \
    X(LLVMIsASwitchInst)                     \
    X(LLVMIsAUnreachableInst)                \
    X(LLVMIsNull)                            \
    X(LLVMIsUndef)                           \
    X(LLVMOffsetOfElement)                   \
    X(LLVMParseBitcodeInContext2)            \
    X(LLVMStructGetTypeAtIndex)              \
    X(LLVMTypeOf)                            \
    NIGHTCAP_LLVM_SINCE_22(X)

namespace nightcap::air {
namespace llvm __attribute__((visibility("hidden"))) {

#define NIGHTCAP_LLVM_DECLARE(name) extern decltype(&::name) name;
    NIGHTCAP_LLVM_FUNCTIONS(NIGHTCAP_LLVM_DECLARE)
#undef NIGHTCAP_LLVM_DECLARE

    // Loads the library and every function once; later calls return the first outcome.
    Result<void> Load();

}  // namespace llvm
}  // namespace nightcap::air

// Each call site's LLVMName(...) goes through the table above.
#ifndef NIGHTCAP_AIR_LLVM_TABLE
#define LLVMABISizeOfType ::nightcap::air::llvm::LLVMABISizeOfType
#define LLVMConstIntGetSExtValue ::nightcap::air::llvm::LLVMConstIntGetSExtValue
#define LLVMConstIntGetZExtValue ::nightcap::air::llvm::LLVMConstIntGetZExtValue
#define LLVMConstRealGetDouble ::nightcap::air::llvm::LLVMConstRealGetDouble
#define LLVMContextCreate ::nightcap::air::llvm::LLVMContextCreate
#define LLVMContextDispose ::nightcap::air::llvm::LLVMContextDispose
#define LLVMContextSetDiagnosticHandler ::nightcap::air::llvm::LLVMContextSetDiagnosticHandler
#define LLVMCountBasicBlocks ::nightcap::air::llvm::LLVMCountBasicBlocks
#define LLVMCountIncoming ::nightcap::air::llvm::LLVMCountIncoming
#define LLVMCountParams ::nightcap::air::llvm::LLVMCountParams
#define LLVMCountStructElementTypes ::nightcap::air::llvm::LLVMCountStructElementTypes
#define LLVMCreateMemoryBufferWithMemoryRange ::nightcap::air::llvm::LLVMCreateMemoryBufferWithMemoryRange
#define LLVMDisposeMemoryBuffer ::nightcap::air::llvm::LLVMDisposeMemoryBuffer
#define LLVMDisposeMessage ::nightcap::air::llvm::LLVMDisposeMessage
#define LLVMDisposeModule ::nightcap::air::llvm::LLVMDisposeModule
#define LLVMGetAggregateElement ::nightcap::air::llvm::LLVMGetAggregateElement
#define LLVMGetAllocatedType ::nightcap::air::llvm::LLVMGetAllocatedType
#define LLVMGetArrayLength2 ::nightcap::air::llvm::LLVMGetArrayLength2
#define LLVMGetBasicBlockTerminator ::nightcap::air::llvm::LLVMGetBasicBlockTerminator
#define LLVMGetCalledValue ::nightcap::air::llvm::LLVMGetCalledValue
#define LLVMGetCondition ::nightcap::air::llvm::LLVMGetCondition
#define LLVMGetConstOpcode ::nightcap::air::llvm::LLVMGetConstOpcode
#define LLVMGetDiagInfoDescription ::nightcap::air::llvm::LLVMGetDiagInfoDescription
#define LLVMGetElementType ::nightcap::air::llvm::LLVMGetElementType
#define LLVMGetFCmpPredicate ::nightcap::air::llvm::LLVMGetFCmpPredicate
#define LLVMGetFirstBasicBlock ::nightcap::air::llvm::LLVMGetFirstBasicBlock
#define LLVMGetFirstFunction ::nightcap::air::llvm::LLVMGetFirstFunction
#define LLVMGetFirstInstruction ::nightcap::air::llvm::LLVMGetFirstInstruction
#define LLVMGetFirstUse ::nightcap::air::llvm::LLVMGetFirstUse
#define LLVMGetGEPSourceElementType ::nightcap::air::llvm::LLVMGetGEPSourceElementType
#define LLVMGetICmpPredicate ::nightcap::air::llvm::LLVMGetICmpPredicate
#define LLVMGetIncomingBlock ::nightcap::air::llvm::LLVMGetIncomingBlock
#define LLVMGetIncomingValue ::nightcap::air::llvm::LLVMGetIncomingValue
#define LLVMGetIndices ::nightcap::air::llvm::LLVMGetIndices
#define LLVMGetInitializer ::nightcap::air::llvm::LLVMGetInitializer
#define LLVMGetInstructionOpcode ::nightcap::air::llvm::LLVMGetInstructionOpcode
#define LLVMGetInstructionParent ::nightcap::air::llvm::LLVMGetInstructionParent
#define LLVMGetIntTypeWidth ::nightcap::air::llvm::LLVMGetIntTypeWidth
#define LLVMGetMaskValue ::nightcap::air::llvm::LLVMGetMaskValue
#define LLVMGetMDNodeNumOperands ::nightcap::air::llvm::LLVMGetMDNodeNumOperands
#define LLVMGetMDNodeOperands ::nightcap::air::llvm::LLVMGetMDNodeOperands
#define LLVMGetMDString ::nightcap::air::llvm::LLVMGetMDString
#define LLVMGetModuleDataLayout ::nightcap::air::llvm::LLVMGetModuleDataLayout
#define LLVMGetNamedMetadataNumOperands ::nightcap::air::llvm::LLVMGetNamedMetadataNumOperands
#define LLVMGetNamedMetadataOperands ::nightcap::air::llvm::LLVMGetNamedMetadataOperands
#define LLVMGetNextBasicBlock ::nightcap::air::llvm::LLVMGetNextBasicBlock
#define LLVMGetNextFunction ::nightcap::air::llvm::LLVMGetNextFunction
#define LLVMGetNextInstruction ::nightcap::air::llvm::LLVMGetNextInstruction
#define LLVMGetNextUse ::nightcap::air::llvm::LLVMGetNextUse
#define LLVMGetNumArgOperands ::nightcap::air::llvm::LLVMGetNumArgOperands
#define LLVMGetNumIndices ::nightcap::air::llvm::LLVMGetNumIndices
#define LLVMGetNumMaskElements ::nightcap::air::llvm::LLVMGetNumMaskElements
#define LLVMGetNumOperands ::nightcap::air::llvm::LLVMGetNumOperands
#define LLVMGetNumSuccessors ::nightcap::air::llvm::LLVMGetNumSuccessors
#define LLVMGetOperand ::nightcap::air::llvm::LLVMGetOperand
#define LLVMGetParam ::nightcap::air::llvm::LLVMGetParam
#define LLVMGetPointerAddressSpace ::nightcap::air::llvm::LLVMGetPointerAddressSpace
#define LLVMGetReturnType ::nightcap::air::llvm::LLVMGetReturnType
#define LLVMGetSuccessor ::nightcap::air::llvm::LLVMGetSuccessor
#define LLVMGetSwitchCaseValue ::nightcap::air::llvm::LLVMGetSwitchCaseValue
#define LLVMGetTypeKind ::nightcap::air::llvm::LLVMGetTypeKind
#define LLVMGetUndefMaskElem ::nightcap::air::llvm::LLVMGetUndefMaskElem
#define LLVMGetUser ::nightcap::air::llvm::LLVMGetUser
#define LLVMGetValueName ::nightcap::air::llvm::LLVMGetValueName
#define LLVMGetValueName2 ::nightcap::air::llvm::LLVMGetValueName2
#define LLVMGetVectorSize ::nightcap::air::llvm::LLVMGetVectorSize
#define LLVMGlobalGetValueType ::nightcap::air::llvm::LLVMGlobalGetValueType
#define LLVMIsAAllocaInst ::nightcap::air::llvm::LLVMIsAAllocaInst
#define LLVMIsAArgument ::nightcap::air::llvm::LLVMIsAArgument
#define LLVMIsACastInst ::nightcap::air::llvm::LLVMIsACastInst
#define LLVMIsAConstant ::nightcap::air::llvm::LLVMIsAConstant
#define LLVMIsAConstantExpr ::nightcap::air::llvm::LLVMIsAConstantExpr
#define LLVMIsAConstantFP ::nightcap::air::llvm::LLVMIsAConstantFP
#define LLVMIsAConstantInt ::nightcap::air::llvm::LLVMIsAConstantInt
#define LLVMIsAFunction ::nightcap::air::llvm::LLVMIsAFunction
#define LLVMIsAGetElementPtrInst ::nightcap::air::llvm::LLVMIsAGetElementPtrInst
#define LLVMIsAGlobalVariable ::nightcap::air::llvm::LLVMIsAGlobalVariable
#define LLVMIsAInsertValueInst ::nightcap::air::llvm::LLVMIsAInsertValueInst
#define LLVMIsAInstruction ::nightcap::air::llvm::LLVMIsAInstruction
#define LLVMIsAPHINode ::nightcap::air::llvm::LLVMIsAPHINode
#define LLVMIsAReturnInst ::nightcap::air::llvm::LLVMIsAReturnInst
#define LLVMIsASelectInst ::nightcap::air::llvm::LLVMIsASelectInst
#define LLVMIsASwitchInst ::nightcap::air::llvm::LLVMIsASwitchInst
#define LLVMIsAUnreachableInst ::nightcap::air::llvm::LLVMIsAUnreachableInst
#define LLVMIsNull ::nightcap::air::llvm::LLVMIsNull
#define LLVMIsUndef ::nightcap::air::llvm::LLVMIsUndef
#define LLVMOffsetOfElement ::nightcap::air::llvm::LLVMOffsetOfElement
#define LLVMParseBitcodeInContext2 ::nightcap::air::llvm::LLVMParseBitcodeInContext2
#define LLVMStructGetTypeAtIndex ::nightcap::air::llvm::LLVMStructGetTypeAtIndex
#define LLVMTypeOf ::nightcap::air::llvm::LLVMTypeOf
#endif

#endif  // NIGHTCAP_SRC_AIR_LLVM_H_
